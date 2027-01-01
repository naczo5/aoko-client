#include "../src/main/cpp/render_frame_snapshot.h"
#include "../src/main/cpp/screen_projection.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

static void Check(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "FAILED: %s\n", message);
        std::exit(1);
    }
}

static bool Near(float a, float b, float tol) {
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol;
}

struct LocalMatrix {
    float m[16];
};

static LocalMatrix Identity() {
    LocalMatrix m;
    std::memset(m.m, 0, sizeof(m.m));
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    return m;
}

static void TestMatrixMultiply() {
    LocalMatrix a = Identity();
    LocalMatrix b = Identity();
    for (int i = 0; i < 16; ++i) {
        a.m[i] = static_cast<float>(i + 1);
        b.m[i] = static_cast<float>(16 - i);
    }
    float out[16];
    lc::MultiplyMat4(a.m, b.m, out);
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float expected = 0.0f;
            for (int k = 0; k < 4; ++k) {
                expected += a.m[k * 4 + row] * b.m[col * 4 + k];
            }
            Check(Near(out[col * 4 + row], expected, 1e-4f), "MultiplyMat4 element");
        }
    }
    // Aliasing out == a must work.
    LocalMatrix copyA = a;
    lc::MultiplyMat4(copyA.m, b.m, copyA.m);
    for (int i = 0; i < 16; ++i) Check(Near(copyA.m[i], out[i], 1e-4f), "MultiplyMat4 aliasing");
}

static void TestClampPartialTicks() {
    Check(lc::ClampPartialTicks(-1.0f) == 0.0f, "negative partial clamps to 0");
    Check(lc::ClampPartialTicks(0.0f) == 0.0f, "zero partial stays 0");
    Check(lc::ClampPartialTicks(0.5f) == 0.5f, "mid partial stays");
    Check(lc::ClampPartialTicks(1.0f) == 1.0f, "one partial stays");
    Check(lc::ClampPartialTicks(2.0f) == 1.0f, "above-one partial clamps to 1");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    Check(lc::ClampPartialTicks(nan) == 0.0f, "NaN partial clamps to 0");
    Check(lc::ClampPartialTicks(-inf) == 0.0f, "-inf partial clamps to 0");
    Check(lc::ClampPartialTicks(inf) == 1.0f, "+inf partial clamps to 1");
}

static void TestInterpolateTeleportGuard() {
    lc::RenderVec3 prev = lc::MakeRenderVec3(0, 0, 0);
    lc::RenderVec3 cur = lc::MakeRenderVec3(10, 0, 0);
    lc::RenderVec3 mid = lc::InterpolatePos(prev, cur, 0.5f);
    Check(Near(static_cast<float>(mid.x), 5.0f, 1e-6f), "linear interpolation x");

    // 64-block jump still interpolates.
    cur = lc::MakeRenderVec3(64, 0, 0);
    mid = lc::InterpolatePos(prev, cur, 0.5f);
    Check(Near(static_cast<float>(mid.x), 32.0f, 1e-5f), "64-block delta interpolates");

    // 65-block jump snaps to current.
    cur = lc::MakeRenderVec3(65, 0, 0);
    mid = lc::InterpolatePos(prev, cur, 0.5f);
    Check(Near(static_cast<float>(mid.x), 65.0f, 1e-5f), "65-block delta snaps to current");

    // 3D diagonal > 64 blocks snaps too (40,40,40 has length 69.28).
    cur = lc::MakeRenderVec3(40, 40, 40);
    mid = lc::InterpolatePos(prev, cur, 0.5f);
    Check(Near(static_cast<float>(mid.x), 40.0f, 1e-5f), "diagonal teleport snaps");

    double ox = 0, oy = 0, oz = 0;
    lc::InterpolatePos(0, 0, 0, 10, 20, 30, 0.25f, &ox, &oy, &oz);
    Check(Near(static_cast<float>(ox), 2.5f, 1e-5f) &&
          Near(static_cast<float>(oy), 5.0f, 1e-5f) &&
          Near(static_cast<float>(oz), 7.5f, 1e-5f), "scalar interpolation overload");

    // Clamped partial ticks inside interpolation.
    mid = lc::InterpolatePos(prev, lc::MakeRenderVec3(10, 0, 0), 5.0f);
    Check(Near(static_cast<float>(mid.x), 10.0f, 1e-5f), "partial ticks clamped inside interpolation");

    // Non-finite positions snap to current.
    mid = lc::InterpolatePos(lc::MakeRenderVec3(std::numeric_limits<double>::quiet_NaN(), 0, 0),
                             lc::MakeRenderVec3(7, 8, 9), 0.5f);
    Check(Near(static_cast<float>(mid.x), 7.0f, 1e-5f) &&
          Near(static_cast<float>(mid.y), 8.0f, 1e-5f) &&
          Near(static_cast<float>(mid.z), 9.0f, 1e-5f), "non-finite snaps to current");
}

static void TestWorldMatrixValidation() {
    float zero[16] = {};
    Check(!lc::IsValidWorldMatrix(zero), "zero matrix rejected");
    float ident[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
    Check(!lc::IsValidWorldMatrix(ident), "identity/affine matrix rejected");

    float ortho[16] = {};
    ortho[0] = 2.0f / 1280.0f;
    ortho[5] = 2.0f / 720.0f;
    ortho[10] = -2.0f / 100.0f;
    ortho[15] = 1.0f;
    Check(!lc::IsValidWorldMatrix(ortho), "ortho matrix rejected");

    LocalMatrix view;
    LocalMatrix proj;
    lc::BuildCameraViewMatrix(37.0f, -21.0f, view);
    lc::BuildPerspectiveMatrix(70.0f, 16.0f / 9.0f, 0.05f, 1024.0f, proj);
    float vp[16];
    lc::MultiplyMat4(proj.m, view.m, vp);
    Check(lc::IsValidWorldMatrix(vp), "perspective viewProj accepted");

    float nanMat[16];
    std::memcpy(nanMat, vp, sizeof(nanMat));
    nanMat[7] = std::numeric_limits<float>::quiet_NaN();
    Check(!lc::IsValidWorldMatrix(nanMat), "NaN matrix rejected");

    // Looking straight up still has a valid perspective w-row even though m[11] ~ 0.
    LocalMatrix upView;
    LocalMatrix upProj;
    lc::BuildCameraViewMatrix(0.0f, 90.0f, upView);
    lc::BuildPerspectiveMatrix(70.0f, 16.0f / 9.0f, 0.05f, 1024.0f, upProj);
    float upVp[16];
    lc::MultiplyMat4(upProj.m, upView.m, upVp);
    Check(lc::IsValidWorldMatrix(upVp), "perspective at pitch 90 still valid");

    // 1.8.9 orientCamera bakes translation (eye-height offset, view bob, F5
    // third-person pullback) into GL_MODELVIEW_MATRIX, making viewProj[15] != 0.
    LocalMatrix f5View;
    lc::BuildCameraViewMatrix(20.0f, 30.0f, f5View);
    f5View.m[14] = -4.0f;
    float f5Vp[16];
    lc::MultiplyMat4(upProj.m, f5View.m, f5Vp);
    Check(std::fabs(f5Vp[15]) > 1.0f, "translated view produces non-zero m[15]");
    Check(lc::IsValidWorldMatrix(f5Vp), "translated perspective viewProj accepted");
}

static void TestProjectionMatchesTwoStage() {
    const int w = 1280, h = 720;
    const float yaw = 30.0f, pitch = -15.0f, fov = 70.0f;
    const float nearClip = 0.05f;

    LocalMatrix view, proj;
    lc::BuildCameraViewMatrix(yaw, pitch, view);
    lc::BuildPerspectiveMatrix(fov, static_cast<float>(w) / static_cast<float>(h),
                               0.05f, 1024.0f, proj);
    lc::RenderFrameSnapshot snap;
    std::memset(&snap, 0, sizeof(snap));
    lc::MultiplyMat4(proj.m, view.m, snap.viewProj);
    snap.camX = 10.0;
    snap.camY = 64.0;
    snap.camZ = -5.0;
    snap.partialTicks = 0.5f;
    snap.yaw = yaw;
    snap.pitch = pitch;
    snap.fov = fov;
    snap.worldId = 42;
    snap.frameId = 7;
    snap.flags = lc::MakeFrameFlags(lc::Modern26Hook, true);
    Check(lc::FrameSource(snap.flags) == lc::Modern26Hook, "source encoded in flags");
    Check(lc::FrameHasMatrix(snap.flags), "matrix flag encoded in flags");

    lc::ViewProjector projector;
    Check(projector.Build(snap, w, h, nearClip), "ViewProjector builds with matrix");
    Check(projector.valid && projector.matrixValid && !projector.angleFallback,
          "matrix path selected");

    // Construct a camera-relative point in front of the camera using the same
    // rotation basis as BuildCameraViewMatrix.
    const float pi = 3.14159265358979323846f;
    const float yr = yaw * pi / 180.0f, pr = pitch * pi / 180.0f;
    const float sinY = std::sin(yr), cosY = std::cos(yr);
    const float sinP = std::sin(pr), cosP = std::cos(pr);
    const float forward[3] = { -sinY * cosP, -sinP, cosY * cosP };
    const float right[3] = { -cosY, 0.0f, -sinY };
    const float up[3] = { -sinY * sinP, cosP, cosY * sinP };
    const double rx = forward[0] * 12.0 + right[0] * 2.0 + up[0] * 1.0;
    const double ry = forward[1] * 12.0 + right[1] * 2.0 + up[1] * 1.0;
    const double rz = forward[2] * 12.0 + right[2] * 2.0 + up[2] * 1.0;

    float twoX = 0, twoY = 0;
    Check(lc::ProjectPointToViewport<float>(rx, ry, rz, view, proj, w, h, nearClip,
                                            &twoX, &twoY),
          "two-stage projection succeeds");
    float jx = 0, jy = 0;
    Check(projector.Project(snap.camX + rx, snap.camY + ry, snap.camZ + rz, &jx, &jy),
          "ViewProjector projects world point");
    Check(Near(jx, twoX, 0.05f) && Near(jy, twoY, 0.05f),
          "one-multiply projection matches two-stage projection");
    Check(Near(jx, static_cast<float>(w) * 0.5f, 200.0f) &&
          Near(jy, static_cast<float>(h) * 0.5f, 200.0f),
          "projected point is near screen center");

    // Point behind camera fails near-clip.
    float bx = 0, by = 0;
    Check(!projector.ProjectRelative(-forward[0] * 5.0, -forward[1] * 5.0,
                                     -forward[2] * 5.0, &bx, &by),
          "behind-camera point rejected");

    // Very near point (clip w = 0.01 < nearClip) rejected; 0.2 accepted.
    Check(!projector.ProjectRelative(forward[0] * 0.01, forward[1] * 0.01,
                                     forward[2] * 0.01, &bx, &by),
          "point inside near plane rejected");
    Check(projector.ProjectRelative(forward[0] * 0.2, forward[1] * 0.2,
                                    forward[2] * 0.2, &bx, &by),
          "point past near plane accepted");

    // Off-screen points are still mapped (caller clips), matching screen_projection.
    float offX = 0, offY = 0;
    const double ox = forward[0] * 5.0 + right[0] * 60.0;
    const double oy = forward[1] * 5.0 + right[1] * 60.0;
    const double oz = forward[2] * 5.0 + right[2] * 60.0;
    float twoOffX = 0, twoOffY = 0;
    Check(lc::ProjectPointToViewport<float>(ox, oy, oz, view, proj, w, h, nearClip,
                                            &twoOffX, &twoOffY),
          "two-stage projects off-screen point");
    Check(projector.ProjectRelative(ox, oy, oz, &offX, &offY),
          "ViewProjector projects off-screen point");
    Check(offX > static_cast<float>(w), "off-screen point maps beyond right edge");
    Check(Near(offX, twoOffX, 0.2f) && Near(offY, twoOffY, 0.2f),
          "off-screen projection matches two-stage");
}

static void TestAngleFallbackAndInvalidMatrixFallback() {
    const int w = 1024, h = 768;
    const float yaw = 125.0f, pitch = 22.0f, fov = 85.0f;
    const float nearClip = 0.05f;

    lc::RenderFrameSnapshot snap;
    std::memset(&snap, 0, sizeof(snap));
    snap.camX = 100.0;
    snap.camY = -2.0;
    snap.camZ = 50.0;
    snap.partialTicks = 0.75f;
    snap.yaw = yaw;
    snap.pitch = pitch;
    snap.fov = fov;
    snap.worldId = 3;
    snap.flags = lc::MakeFrameFlags(lc::WorkerFallback, false);

    lc::ViewProjector fallback;
    Check(fallback.Build(snap, w, h, nearClip), "ViewProjector angle fallback builds");
    Check(fallback.valid && !fallback.matrixValid && fallback.angleFallback,
          "angle fallback path selected");

    const double relX = 3.0, relY = 1.5, relZ = -14.0;
    float fx = 0, fy = 0, ax = 0, ay = 0;
    Check(fallback.ProjectRelative(relX, relY, relZ, &fx, &fy), "angle fallback projects");
    Check(lc::ProjectCameraAnglesToViewport(relX, relY, relZ, yaw, pitch, fov, w, h,
                                            nearClip, &ax, &ay),
          "screen_projection angle helper projects");
    Check(Near(fx, ax, 0.02f) && Near(fy, ay, 0.02f),
          "angle fallback matches screen_projection angle helper");

    // kMatrixValid set, but the matrix is an ortho UI matrix: must reject it
    // and fall back to camera angles instead of using the matrix.
    lc::RenderFrameSnapshot bad;
    std::memset(&bad, 0, sizeof(bad));
    bad.camX = snap.camX;
    bad.camY = snap.camY;
    bad.camZ = snap.camZ;
    bad.yaw = yaw;
    bad.pitch = pitch;
    bad.fov = fov;
    bad.flags = lc::MakeFrameFlags(lc::Modern21Hook, true);
    bad.viewProj[0] = 2.0f / static_cast<float>(w);
    bad.viewProj[5] = 2.0f / static_cast<float>(h);
    bad.viewProj[10] = -2.0f / 100.0f;
    bad.viewProj[15] = 1.0f;
    lc::ViewProjector orthoFallback;
    Check(orthoFallback.Build(bad, w, h, nearClip), "ortho matrix rejected -> angle fallback builds");
    Check(orthoFallback.valid && !orthoFallback.matrixValid && orthoFallback.angleFallback,
          "ortho matrix did not pass as matrix path");
    float ox = 0, oy = 0;
    Check(orthoFallback.ProjectRelative(relX, relY, relZ, &ox, &oy), "ortho fallback projects");
    Check(Near(ox, ax, 0.02f) && Near(oy, ay, 0.02f), "ortho fallback matches angle projection");

    // Invalid/absent snapshot flags fail build and projection.
    lc::RenderFrameSnapshot invalid;
    std::memset(&invalid, 0, sizeof(invalid));
    lc::ViewProjector none;
    Check(!none.Build(invalid, w, h, nearClip), "invalid snapshot rejected");
    Check(!none.Project(0, 0, 0, &ox, &oy), "invalid projector rejects projection");
}

struct SeqlockWriterArgs {
    lc::RenderFrameSeqlock* lock;
    std::atomic<bool>* done;
    std::atomic<long>* writes;
};

static DWORD WINAPI SeqlockWriterProc(LPVOID raw) {
    SeqlockWriterArgs* args = static_cast<SeqlockWriterArgs*>(raw);
    for (uint32_t i = 1; i <= 120000u; ++i) {
        lc::RenderFrameSnapshot s;
        std::memset(&s, 0, sizeof(s));
        s.flags = lc::MakeFrameFlags(lc::Modern26Hook, true);
        s.frameId = i;
        s.worldId = 0x77AB000000000000ULL | static_cast<uint64_t>(i);
        s.camX = static_cast<double>(i) * 0.25;
        s.camY = -static_cast<double>(i);
        s.camZ = static_cast<double>(i) * 0.5;
        s.partialTicks = static_cast<float>(i % 1000u) / 1000.0f;
        s.yaw = static_cast<float>(i % 360u);
        s.pitch = -static_cast<float>(i % 180u);
        s.fov = 70.0f;
        s.viewProj[0] = static_cast<float>(i) * 0.5f;
        s.viewProj[15] = -static_cast<float>(i);
        for (int k = 0; k < 16; ++k) s.viewProj[k] = static_cast<float>(i) + static_cast<float>(k);
        if (args->lock->write(s)) args->writes->fetch_add(1, std::memory_order_relaxed);
    }
    args->done->store(true, std::memory_order_release);
    return 0;
}

struct SeqlockReaderArgs {
    const lc::RenderFrameSeqlock* lock;
    std::atomic<bool>* done;
    std::atomic<bool>* failed;
    std::atomic<long>* validReads;
    std::atomic<long>* tornReads;
};

static DWORD WINAPI SeqlockReaderProc(LPVOID raw) {
    SeqlockReaderArgs* args = static_cast<SeqlockReaderArgs*>(raw);
    bool sawValid = false;
    while (!sawValid || !args->done->load(std::memory_order_acquire)) {
        lc::RenderFrameSnapshot out;
        for (int i = 0; i < 1000; ++i) {
            if (args->lock->read(out)) {
                sawValid = true;
                args->validReads->fetch_add(1, std::memory_order_relaxed);
                const uint32_t id = out.frameId;
                const bool ok =
                    lc::FrameIsValid(out.flags) &&
                    lc::FrameSource(out.flags) == lc::Modern26Hook &&
                    lc::FrameHasMatrix(out.flags) &&
                    out.worldId == (0x77AB000000000000ULL | static_cast<uint64_t>(id)) &&
                    out.camX == static_cast<double>(id) * 0.25 &&
                    out.camY == -static_cast<double>(id) &&
                    out.camZ == static_cast<double>(id) * 0.5 &&
                    out.fov == 70.0f &&
                    out.viewProj[0] == static_cast<float>(id) +
                                           static_cast<float>(0) &&
                    out.viewProj[15] == static_cast<float>(id) + 15.0f;
                if (!ok) {
                    args->failed->store(true, std::memory_order_release);
                    return 0;
                }
            } else {
                args->tornReads->fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    return 0;
}

static void TestSeqlockBasicAndConcurrent() {
    lc::RenderFrameSeqlock lock;
    lc::RenderFrameSnapshot out;
    Check(!lock.read(out), "initial seqlock read returns false");

    lc::RenderFrameSnapshot s;
    std::memset(&s, 0, sizeof(s));
    s.flags = lc::MakeFrameFlags(lc::LegacyHook, true);
    s.frameId = 1;
    s.worldId = 9;
    s.camX = 1.5;
    s.partialTicks = 0.5f;
    s.viewProj[0] = 1.0f;
    Check(lock.write(s), "seqlock write succeeds");
    Check(lock.read(out), "seqlock reads valid snapshot");
    Check(out.frameId == 1 && out.worldId == 9 && out.camX == 1.5 &&
          lc::FrameSource(out.flags) == lc::LegacyHook, "seqlock snapshot fields intact");

    lc::RenderFrameSnapshot invalid;
    std::memset(&invalid, 0, sizeof(invalid));
    Check(lock.write(invalid), "seqlock writes invalid snapshot");
    Check(!lock.read(out), "invalid snapshot read returns false");

    lc::RenderFrameSeqlock concurrent;
    std::atomic<bool> done(false);
    std::atomic<bool> failed(false);
    std::atomic<long> writes(0);
    std::atomic<long> validReads(0);
    std::atomic<long> tornReads(0);
    SeqlockWriterArgs wargs = { &concurrent, &done, &writes };
    SeqlockReaderArgs rargs1 = { &concurrent, &done, &failed, &validReads, &tornReads };
    SeqlockReaderArgs rargs2 = rargs1;
    HANDLE readers[2];
    readers[0] = CreateThread(nullptr, 0, SeqlockReaderProc, &rargs1, 0, nullptr);
    readers[1] = CreateThread(nullptr, 0, SeqlockReaderProc, &rargs2, 0, nullptr);
    HANDLE writer = CreateThread(nullptr, 0, SeqlockWriterProc, &wargs, 0, nullptr);
    Check(readers[0] != nullptr && readers[1] != nullptr && writer != nullptr,
          "seqlock test threads created");
    WaitForSingleObject(writer, 30000);
    WaitForSingleObject(readers[0], 30000);
    WaitForSingleObject(readers[1], 30000);
    CloseHandle(writer);
    CloseHandle(readers[0]);
    CloseHandle(readers[1]);
    Check(!failed.load(), "seqlock concurrent reads never observed torn data");
    Check(writes.load() > 0, "seqlock concurrent writer published");
    Check(validReads.load() > 0, "seqlock concurrent readers observed frames");
    (void)tornReads.load();
}

struct SlotWriterArgs {
    lc::SnapshotSlot<lc::RenderPlayersSnapshot>* slot;
    std::atomic<bool>* done;
    std::atomic<long>* writes;
};

static DWORD WINAPI SlotWriterProc(LPVOID raw) {
    SlotWriterArgs* args = static_cast<SlotWriterArgs*>(raw);
    for (uint64_t i = 1; i <= 60000; ++i) {
        std::shared_ptr<lc::RenderPlayersSnapshot> snap =
            std::make_shared<lc::RenderPlayersSnapshot>();
        snap->worldId = 0x55AA000000000000ULL | i;
        snap->tickId = i;
        lc::RenderPlayerRecord rec;
        rec.name = "Player";
        rec.heldItem = "Sword";
        rec.curX = static_cast<double>(i);
        rec.prevX = static_cast<double>(i - 1);
        rec.hp = 20.0f;
        rec.displayHp = 20.0f;
        rec.flags = lc::kPlayerHealthKnown;
        snap->players.push_back(rec);
        args->slot->store(snap);
        args->writes->fetch_add(1, std::memory_order_relaxed);
    }
    args->done->store(true, std::memory_order_release);
    return 0;
}

struct SlotReaderArgs {
    const lc::SnapshotSlot<lc::RenderPlayersSnapshot>* slot;
    std::atomic<bool>* done;
    std::atomic<bool>* failed;
    std::atomic<long>* reads;
};

static DWORD WINAPI SlotReaderProc(LPVOID raw) {
    SlotReaderArgs* args = static_cast<SlotReaderArgs*>(raw);
    bool sawSnapshot = false;
    while (!sawSnapshot || !args->done->load(std::memory_order_acquire)) {
        for (int i = 0; i < 1000; ++i) {
            std::shared_ptr<const lc::RenderPlayersSnapshot> snap = args->slot->load();
            if (!snap) continue;
            sawSnapshot = true;
            args->reads->fetch_add(1, std::memory_order_relaxed);
            const bool ok =
                snap->worldId == (0x55AA000000000000ULL | snap->tickId) &&
                snap->players.size() == 1 &&
                snap->players[0].name == "Player" &&
                snap->players[0].heldItem == "Sword" &&
                snap->players[0].curX == static_cast<double>(snap->tickId) &&
                snap->players[0].HealthKnown();
            if (!ok) {
                args->failed->store(true, std::memory_order_release);
                return 0;
            }
        }
    }
    return 0;
}

static void TestSnapshotSlotBasicAndConcurrent() {
    {
        lc::SnapshotSlot<lc::RenderPlayersSnapshot> slot;
        Check(!slot.load(), "empty SnapshotSlot loads null");
        std::shared_ptr<lc::RenderPlayersSnapshot> snap =
            std::make_shared<lc::RenderPlayersSnapshot>();
        snap->worldId = 9;
        snap->tickId = 3;
        lc::RenderPlayerRecord rec;
        rec.name = "Alex";
        rec.heldItem = "Bow";
        rec.curX = 1.25;
        rec.hp = 18.0f;
        rec.displayHp = 16.0f;
        rec.absorption = 4.0f;
        rec.armor = 7;
        rec.hurtTime = 2;
        rec.flags = lc::kPlayerHealthKnown | lc::kPlayerRawSpoofed;
        snap->players.push_back(rec);
        slot.store(snap);
        std::shared_ptr<const lc::RenderPlayersSnapshot> loaded = slot.load();
        Check(loaded && loaded->worldId == 9 && loaded->tickId == 3 &&
              loaded->players.size() == 1, "SnapshotSlot loads stored snapshot");
        Check(loaded->players[0].name == "Alex" &&
              loaded->players[0].heldItem == "Bow" &&
              loaded->players[0].HealthKnown() &&
              loaded->players[0].RawSpoofed(),
              "RenderPlayerRecord fields/flags intact");
        // Removing the slot's reference keeps the reader's copy alive.
        slot.reset();
        Check(!slot.load(), "SnapshotSlot reset loads null");
        Check(loaded && loaded->players[0].curX == 1.25,
              "SnapshotSlot reader copy outlives slot reset");
        loaded.reset();
    }

    lc::SnapshotSlot<lc::RenderPlayersSnapshot> slot;
    std::atomic<bool> done(false);
    std::atomic<bool> failed(false);
    std::atomic<long> writes(0);
    std::atomic<long> reads(0);
    SlotWriterArgs wargs = { &slot, &done, &writes };
    SlotReaderArgs rargs1 = { &slot, &done, &failed, &reads };
    SlotReaderArgs rargs2 = rargs1;
    HANDLE readers[2];
    readers[0] = CreateThread(nullptr, 0, SlotReaderProc, &rargs1, 0, nullptr);
    readers[1] = CreateThread(nullptr, 0, SlotReaderProc, &rargs2, 0, nullptr);
    HANDLE writer = CreateThread(nullptr, 0, SlotWriterProc, &wargs, 0, nullptr);
    Check(readers[0] != nullptr && readers[1] != nullptr && writer != nullptr,
          "SnapshotSlot test threads created");
    WaitForSingleObject(writer, 30000);
    WaitForSingleObject(readers[0], 30000);
    WaitForSingleObject(readers[1], 30000);
    CloseHandle(writer);
    CloseHandle(readers[0]);
    CloseHandle(readers[1]);
    Check(!failed.load(), "SnapshotSlot concurrent loads always internally consistent");
    Check(writes.load() > 0 && reads.load() > 0, "SnapshotSlot concurrent progress");
}

static void TestResolveInterpPartialTicks() {
    Check(lc::ResolveInterpPartialTicks(true, true, 100, 0.25f, true, 100, 0, 0) == 0.25,
          "matching tick uses frame partialTicks");
    Check(lc::ResolveInterpPartialTicks(true, true, 101, 0.05f, true, 100, 0, 0) == 1.0,
          "worker 1 tick behind holds at 1.0 instead of snapping back");
    Check(lc::ResolveInterpPartialTicks(true, true, 100, 0.95f, true, 101, 0, 0) == 0.0,
          "worker 1 tick ahead holds at 0.0 instead of snapping forward");
    Check(lc::ResolveInterpPartialTicks(true, true, 10, 0.4f, true, 200, 0, 0) ==
              static_cast<double>(0.4f),
          "large tick jump (reset/respawn) falls back to frame partialTicks");
    Check(lc::ResolveInterpPartialTicks(true, false, 0, 0.75f, true, 100, 0, 0) == 0.75,
          "missing tick metadata uses frame partialTicks");
    Check(lc::ResolveInterpPartialTicks(false, false, 0, 1.0f, false, 0, 125u, 100u) == 0.5,
          "worker fallback uses elapsed ms / 50");
    Check(lc::ResolveInterpPartialTicks(false, false, 0, 1.0f, false, 0, 300u, 100u) == 1.0,
          "worker fallback clamps at 1.0");
}

int main() {
    TestMatrixMultiply();
    TestClampPartialTicks();
    TestInterpolateTeleportGuard();
    TestWorldMatrixValidation();
    TestProjectionMatchesTwoStage();
    TestAngleFallbackAndInvalidMatrixFallback();
    TestSeqlockBasicAndConcurrent();
    TestSnapshotSlotBasicAndConcurrent();
    TestResolveInterpPartialTicks();
    std::printf("render_frame_snapshot_tests: all passed\n");
    return 0;
}
