#pragma once

// Frame-synchronized render snapshot shared by the native bridges and their
// overlay draw path. Header-only and free of JNI/OS dependencies so the pure
// math and concurrency pieces can be unit tested without a JVM.

#include "screen_projection.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace lc {

enum RenderFrameFlag : uint8_t {
    kValid = 1u << 0,
    kMatrixValid = 1u << 1,
    kSourceShift = 2,
    kSourceMask = 3u << 2,
    kHasTickId = 1u << 4
};

enum RenderFrameSource : uint8_t {
    WorkerFallback = 0,
    LegacyHook = 1,
    Modern21Hook = 2,
    Modern26Hook = 3
};

inline bool FrameIsValid(uint8_t flags) {
    return (flags & kValid) != 0;
}

inline bool FrameHasMatrix(uint8_t flags) {
    return (flags & kMatrixValid) != 0;
}

inline bool FrameHasTickId(uint8_t flags) {
    return (flags & kHasTickId) != 0;
}

inline RenderFrameSource FrameSource(uint8_t flags) {
    return static_cast<RenderFrameSource>((flags >> kSourceShift) & 3u);
}

inline uint8_t MakeFrameFlags(RenderFrameSource source, bool matrixValid,
                              bool hasTickId = false) {
    uint8_t flags = static_cast<uint8_t>(
        (static_cast<uint8_t>(source) << kSourceShift) & kSourceMask);
    flags |= kValid;
    if (matrixValid) flags |= kMatrixValid;
    if (hasTickId) flags |= kHasTickId;
    return flags;
}

// One rendered-world state, published by the render thread hook (or the worker
// fallback) and copied lock-free by overlay/state consumers. POD; trivially
// copyable so the seqlock can memcpy it.
struct RenderFrameSnapshot {
    enum : uint8_t {
        kValid = lc::kValid,
        kMatrixValid = lc::kMatrixValid,
        kHasTickId = lc::kHasTickId
    };
    float viewProj[16];      // column-major Projection * View (final frame matrix)
    double camX;
    double camY;
    double camZ;
    float partialTicks;      // clamped [0, 1]
    float yaw;               // degrees, Minecraft convention
    float pitch;             // degrees, positive looks down
    float fov;               // vertical FOV in degrees
    uint64_t worldId;        // 0 when not inside a captured world
    uint32_t frameId;        // monotonic per published frame
    int32_t tickId;          // player tickCount when kHasTickId is set
    uint8_t flags;           // RenderFrameFlag bits + RenderFrameSource bits
    uint8_t reserved[3];
};

// Single-writer seqlock (odd -> copy -> even, release/acquire). Writer is a
// CAS so a concurrent worker fallback publish can never corrupt a render-thread
// publish; readers never block and fail closed on a torn or invalid snapshot.
class RenderFrameSeqlock {
public:
    static const int kMaxReadAttempts = 16;

    RenderFrameSeqlock() : seq_(0) {
        for (std::size_t i = 0; i < kWordCount; ++i) {
            words_[i].store(0, std::memory_order_relaxed);
        }
    }

    RenderFrameSeqlock(const RenderFrameSeqlock&) = delete;
    RenderFrameSeqlock& operator=(const RenderFrameSeqlock&) = delete;

    // Returns false when another writer is currently inside the copy window.
    // Callers should drop that frame instead of waiting on the render thread.
    bool write(const RenderFrameSnapshot& snapshot) {
        uint32_t expected = seq_.load(std::memory_order_relaxed);
        if (expected & 1u) return false;
        if (!seq_.compare_exchange_strong(expected, expected + 1u,
                                          std::memory_order_acq_rel,
                                          std::memory_order_relaxed)) {
            return false;
        }
        uint64_t buf[kWordCount];
        buf[kWordCount - 1] = 0;
        std::memcpy(buf, &snapshot, sizeof(snapshot));
        for (std::size_t i = 0; i < kWordCount; ++i) {
            words_[i].store(buf[i], std::memory_order_relaxed);
        }
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(expected + 2u, std::memory_order_release);
        return true;
    }

    // Lock-free bounded retry. Returns false if a writer kept the slot busy or
    // if the snapshot is not marked kValid; `out` is only trusted on true.
    bool read(RenderFrameSnapshot& out) const {
        for (int attempt = 0; attempt < kMaxReadAttempts; ++attempt) {
            const uint32_t before = seq_.load(std::memory_order_acquire);
            if (before & 1u) continue;
            uint64_t buf[kWordCount];
            for (std::size_t i = 0; i < kWordCount; ++i) {
                buf[i] = words_[i].load(std::memory_order_relaxed);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t after = seq_.load(std::memory_order_acquire);
            if (before != after) continue;
            RenderFrameSnapshot copy;
            std::memcpy(&copy, buf, sizeof(copy));
            out = copy;
            return (out.flags & kValid) != 0;
        }
        return false;
    }

    uint32_t sequence() const {
        return seq_.load(std::memory_order_acquire);
    }

private:
    static const std::size_t kWordCount =
        (sizeof(RenderFrameSnapshot) + sizeof(uint64_t) - 1u) / sizeof(uint64_t);
    std::atomic<uint32_t> seq_;
    std::atomic<uint64_t> words_[kWordCount];
};

// Tiny spin lock used only to copy a shared_ptr in/out of SnapshotSlot. The
// critical section is a pointer swap/copy, never held across user code.
class SnapshotSpinLock {
public:
    SnapshotSpinLock() : locked_(false) {}
    SnapshotSpinLock(const SnapshotSpinLock&) = delete;
    SnapshotSpinLock& operator=(const SnapshotSpinLock&) = delete;

    void lock() {
        while (locked_.exchange(true, std::memory_order_acquire)) {}
    }
    void unlock() {
        locked_.store(false, std::memory_order_release);
    }

private:
    std::atomic<bool> locked_;
};

// Holder for an immutable snapshot shared by reference. Readers copy the
// shared_ptr under the tiny lock; the pointed-to object is never mutated.
template <typename T>
class SnapshotSlot {
public:
    SnapshotSlot() {}
    explicit SnapshotSlot(const std::shared_ptr<const T>& initial) : ptr_(initial) {}

    SnapshotSlot(const SnapshotSlot&) = delete;
    SnapshotSlot& operator=(const SnapshotSlot&) = delete;

    void store(std::shared_ptr<const T> next) {
        lock_.lock();
        std::shared_ptr<const T> old = std::move(ptr_);
        ptr_ = std::move(next);
        lock_.unlock();
        // `old` is destroyed after unlock so a reader never waits on a deleter.
    }

    std::shared_ptr<const T> load() const {
        lock_.lock();
        std::shared_ptr<const T> copy = ptr_;
        lock_.unlock();
        return copy;
    }

    void reset() {
        store(std::shared_ptr<const T>());
    }

private:
    mutable SnapshotSpinLock lock_;
    std::shared_ptr<const T> ptr_;
};

enum RenderPlayerFlag : uint8_t {
    kPlayerHealthKnown = 1u << 0,
    kPlayerRawSpoofed = 1u << 1,
    kHealthKnown = kPlayerHealthKnown,
    kRawSpoofed = kPlayerRawSpoofed
};

struct RenderPlayerRecord {
    double prevX;
    double prevY;
    double prevZ;
    double curX;
    double curY;
    double curZ;
    std::string name;
    std::string heldItem;
    float hp;
    float displayHp;
    float absorption;
    int armor;
    int hurtTime;
    uint8_t flags;

    RenderPlayerRecord()
        : prevX(0.0), prevY(0.0), prevZ(0.0),
          curX(0.0), curY(0.0), curZ(0.0),
          hp(0.0f), displayHp(0.0f), absorption(0.0f),
          armor(0), hurtTime(0), flags(0) {}

    bool HealthKnown() const { return (flags & kPlayerHealthKnown) != 0; }
    bool RawSpoofed() const { return (flags & kPlayerRawSpoofed) != 0; }
};

// Immutable player-world snapshot published through SnapshotSlot. Only the
// worker thread builds a new instance; render/overlay readers only read it.
struct RenderPlayersSnapshot {
    uint64_t worldId;
    uint64_t tickId;
    std::vector<RenderPlayerRecord> players;

    RenderPlayersSnapshot() : worldId(0), tickId(0) {}
};

typedef std::shared_ptr<const RenderPlayersSnapshot> RenderPlayersSnapshotPtr;

// ---------- Pure math helpers ----------

inline float ClampPartialTicks(float partialTicks) {
    if (!(partialTicks >= 0.0f)) return 0.0f; // NaN and negative values
    if (partialTicks > 1.0f) return 1.0f;
    return partialTicks;
}

// Align the render-thread partialTicks with an asynchronously sampled entity
// snapshot so tick rollover cannot snap a moving entity backward by one full
// tick (or forward when the worker runs ahead of the renderer).
inline double ResolveInterpPartialTicks(bool hasHookFrame,
                                        bool hasFrameTick, int32_t frameTick,
                                        float framePartial,
                                        bool hasSampleTick, int32_t sampleTick,
                                        uint32_t overlayNowMs, uint32_t sampleMs) {
    if (hasHookFrame) {
        if (hasFrameTick && hasSampleTick) {
            const int64_t delta = static_cast<int64_t>(frameTick) -
                                  static_cast<int64_t>(sampleTick);
            if (delta == 0) return static_cast<double>(ClampPartialTicks(framePartial));
            if (delta > 0 && delta <= 4) return 1.0;
            if (delta < 0 && delta >= -4) return 0.0;
        }
        return static_cast<double>(ClampPartialTicks(framePartial));
    }
    const double elapsed = static_cast<double>(overlayNowMs - sampleMs) / 50.0;
    if (!(elapsed >= 0.0)) return 0.0;
    return elapsed > 1.0 ? 1.0 : elapsed;
}

// Column-major matrix multiply: out = a * b. Safe when out aliases a or b.
inline void MultiplyMat4(const float a[16], const float b[16], float out[16]) {
    float result[16];
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                sum += a[k * 4 + row] * b[col * 4 + k];
            }
            result[col * 4 + row] = sum;
        }
    }
    std::memcpy(out, result, sizeof(result));
}

struct RenderVec3 {
    double x;
    double y;
    double z;
};

inline RenderVec3 MakeRenderVec3(double x, double y, double z) {
    RenderVec3 v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

// Linear interpolation with a 64-block teleport guard: a jump larger than 64
// blocks snaps to the current tick position instead of streaking across the
// world. Non-finite inputs also snap to current.
inline RenderVec3 InterpolatePos(const RenderVec3& prev, const RenderVec3& cur,
                                 float partialTicks) {
    const double t = static_cast<double>(ClampPartialTicks(partialTicks));
    const double dx = cur.x - prev.x;
    const double dy = cur.y - prev.y;
    const double dz = cur.z - prev.z;
    if (!std::isfinite(dx) || !std::isfinite(dy) || !std::isfinite(dz) ||
        !std::isfinite(prev.x) || !std::isfinite(prev.y) || !std::isfinite(prev.z) ||
        !std::isfinite(cur.x) || !std::isfinite(cur.y) || !std::isfinite(cur.z)) {
        return cur;
    }
    // Squared distance > 64^2 blocks is a teleport, not motion.
    if (dx * dx + dy * dy + dz * dz > 64.0 * 64.0) return cur;
    return MakeRenderVec3(prev.x + dx * t, prev.y + dy * t, prev.z + dz * t);
}

inline void InterpolatePos(double prevX, double prevY, double prevZ,
                           double curX, double curY, double curZ,
                           float partialTicks,
                           double* outX, double* outY, double* outZ) {
    const RenderVec3 value = InterpolatePos(
        MakeRenderVec3(prevX, prevY, prevZ), MakeRenderVec3(curX, curY, curZ),
        partialTicks);
    if (outX) *outX = value.x;
    if (outY) *outY = value.y;
    if (outZ) *outZ = value.z;
}

// Rejects non-finite/zero matrices and orthographic (UI) projections. A
// perspective Projection * View matrix always carries a non-zero clip-space w
// row (m[3], m[7], m[11]); ortho has that vector zero (and m[15] == 1). Do not
// reject non-zero m[15]: view matrices that bake camera translation (such as
// 1.8.9 orientCamera's eye-height / bob / third-person offset) produce
// m[15] = -viewZ, which routinely exceeds 0.25.
inline bool IsValidWorldMatrix(const float m[16]) {
    if (!m) return false;
    float maxAbs = 0.0f;
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(m[i])) return false;
        const float value = std::fabs(m[i]);
        if (value > maxAbs) maxAbs = value;
    }
    if (maxAbs < 1e-4f) return false;
    const float wRowNorm = std::sqrt(m[3] * m[3] + m[7] * m[7] + m[11] * m[11]);
    if (wRowNorm < 0.25f) return false;       // affine/orthographic
    return true;
}

// Built once per overlay frame. Projects camera-relative world points with a
// single 4x4 multiply; falls back to the screen_projection.h camera-angle
// matrices when the captured matrix is absent or rejected.
struct ViewProjector {
    float viewProj[16];
    double camX;
    double camY;
    double camZ;
    int width;
    int height;
    float nearClipW;
    uint8_t sourceFlags;
    bool valid;
    bool matrixValid;
    bool angleFallback;

    ViewProjector()
        : camX(0.0), camY(0.0), camZ(0.0), width(0), height(0),
          nearClipW(0.05f), sourceFlags(0), valid(false),
          matrixValid(false), angleFallback(false) {
        std::memset(viewProj, 0, sizeof(viewProj));
    }

    bool Build(const RenderFrameSnapshot& snapshot, int viewportWidth,
               int viewportHeight, float nearClip = 0.05f) {
        std::memset(viewProj, 0, sizeof(viewProj));
        camX = snapshot.camX;
        camY = snapshot.camY;
        camZ = snapshot.camZ;
        width = viewportWidth;
        height = viewportHeight;
        nearClipW = nearClip;
        sourceFlags = snapshot.flags;
        valid = false;
        matrixValid = false;
        angleFallback = false;

        if (!FrameIsValid(snapshot.flags) || viewportWidth <= 1 || viewportHeight <= 1 ||
            !std::isfinite(camX) || !std::isfinite(camY) || !std::isfinite(camZ)) {
            return false;
        }

        if (FrameHasMatrix(snapshot.flags) && IsValidWorldMatrix(snapshot.viewProj)) {
            std::memcpy(viewProj, snapshot.viewProj, sizeof(viewProj));
            matrixValid = true;
            valid = true;
            return true;
        }

        // Angle fallback, identical math to screen_projection.h.
        struct LocalMatrix { float m[16]; };
        LocalMatrix view;
        LocalMatrix proj;
        BuildCameraViewMatrix(snapshot.yaw, snapshot.pitch, view);
        const float aspect = static_cast<float>(viewportWidth) /
                             static_cast<float>(viewportHeight);
        if (!BuildPerspectiveMatrix(snapshot.fov, aspect, 0.05f, 1024.0f, proj)) {
            return false;
        }
        MultiplyMat4(proj.m, view.m, viewProj);
        angleFallback = true;
        valid = IsValidWorldMatrix(viewProj);
        return valid;
    }

    bool ProjectRelative(double relX, double relY, double relZ,
                         float* outX, float* outY) const {
        if (!outX || !outY || !valid || width <= 1 || height <= 1) return false;
        if (!std::isfinite(relX) || !std::isfinite(relY) || !std::isfinite(relZ)) {
            return false;
        }
        const double x = relX;
        const double y = relY;
        const double z = relZ;
        const double clipX = viewProj[0] * x + viewProj[4] * y + viewProj[8] * z + viewProj[12];
        const double clipY = viewProj[1] * x + viewProj[5] * y + viewProj[9] * z + viewProj[13];
        const double clipZ = viewProj[2] * x + viewProj[6] * y + viewProj[10] * z + viewProj[14];
        const double clipW = viewProj[3] * x + viewProj[7] * y + viewProj[11] * z + viewProj[15];
        if (!std::isfinite(clipX) || !std::isfinite(clipY) ||
            !std::isfinite(clipZ) || !std::isfinite(clipW)) {
            return false;
        }
        if (clipW < static_cast<double>(nearClipW)) return false; // behind camera / near clip
        const double ndcX = clipX / clipW;
        const double ndcY = clipY / clipW;
        if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return false;
        const double pixelX = (ndcX + 1.0) * 0.5 * static_cast<double>(width);
        const double pixelY = (1.0 - ndcY) * 0.5 * static_cast<double>(height);
        if (!std::isfinite(pixelX) || !std::isfinite(pixelY)) return false;
        *outX = static_cast<float>(pixelX);
        *outY = static_cast<float>(pixelY);
        return true;
    }

    bool Project(double worldX, double worldY, double worldZ,
                 float* outX, float* outY) const {
        return ProjectRelative(worldX - camX, worldY - camY, worldZ - camZ,
                               outX, outY);
    }
};

} // namespace lc
