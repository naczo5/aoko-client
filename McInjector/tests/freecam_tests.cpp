// Native unit tests for FreecamCore and freecam_bytecode.h.
// Also supports optional `--rewrite <mode> <in.class> <out.class>` CLI mode so
// tests can feed real javac-compiled classes through the rewriter and verify
// them under HotSpot `java -Xverify:all`.

#include "../src/main/cpp/freecam_bytecode.h"
#include "../src/main/cpp/freecam_core.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace lc::freecam;

bool Near(double a, double b, double eps = 1e-4) {
    return std::fabs(a - b) <= eps;
}

FreecamObservation BaseObs() {
    FreecamObservation obs;
    obs.mapped = true;
    obs.inWorld = true;
    obs.worldIdentityValid = true;
    obs.worldIdentity = 42;
    obs.screenOpen = false;
    obs.positionValid = true;
    obs.playerX = 10.0;
    obs.playerY = 64.0;
    obs.playerZ = -20.0;
    obs.eyeYValid = true;
    obs.playerEyeY = 65.62;
    obs.rotationValid = true;
    obs.playerYaw = 0.0f;
    obs.playerPitch = 10.0f;
    obs.thirdPersonView = 0;
    obs.healthValid = true;
    obs.health = 20.0f;
    obs.hurtTimeValid = true;
    obs.hurtTime = 0;
    obs.sneakingValid = true;
    obs.sneaking = false;
    return obs;
}

void TestEnterAndExit() {
    FreecamCore core;
    FreecamConfig cfg;
    FreecamObservation obs = BaseObs();

    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(!core.active());

    cfg.enabled = true;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    assert(core.active());
    FreecamPose p = core.pose();
    assert(Near(p.x, 10.0) && Near(p.y, 65.62) && Near(p.z, -20.0));
    assert(Near(p.bodyX, 10.0) && Near(p.bodyY, 64.0) && Near(p.bodyZ, -20.0));
    assert(Near(p.yaw, 0.0) && Near(p.pitch, 10.0));
    assert(Near(p.distanceFromBody, 1.62));

    cfg.enabled = false;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedManual);
    assert(!core.active());
    assert(!core.disarmedUntilToggle());
}

void TestThirdPersonFrontFlip() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    FreecamObservation obs = BaseObs();
    obs.playerYaw = 30.0f;
    obs.playerPitch = 25.0f;
    obs.thirdPersonView = 2;

    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    FreecamPose p = core.pose();
    // 30 + 180 = 210 -> wrapped to -150, pitch negated to -25.
    assert(Near(p.yaw, -150.0));
    assert(Near(p.pitch, -25.0));
}

void TestKinematicsAndDiagonalNormalization() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    cfg.speed = 1.0f; // 10 blocks/sec
    FreecamObservation obs = BaseObs();
    obs.playerYaw = 0.0f; // facing South (+Z), right is West (-X)
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);

    // Forward for 0.1s at 10 b/s -> +1.0 Z.
    FreecamInput in;
    in.forward = true;
    core.stepCamera(in, 0.1);
    assert(Near(core.pose().x, 10.0));
    assert(Near(core.pose().z, -19.0));

    // Right strafe for 0.1s -> -1.0 X.
    in = FreecamInput();
    in.right = true;
    core.stepCamera(in, 0.1);
    assert(Near(core.pose().x, 9.0));
    assert(Near(core.pose().z, -19.0));

    // Diagonal forward+right for 0.1s -> distance moved equals 1.0 (not sqrt(2)).
    const double sx = core.pose().x;
    const double sz = core.pose().z;
    in = FreecamInput();
    in.forward = true;
    in.right = true;
    core.stepCamera(in, 0.1);
    const double moved = std::hypot(core.pose().x - sx, core.pose().z - sz);
    assert(Near(moved, 1.0));
    assert(core.pose().x < sx && core.pose().z > sz);

    // Sprint doubles speed; dt is clamped to 0.1s even if caller passes 5.0s.
    const double sy = core.pose().y;
    in = FreecamInput();
    in.up = true;
    in.sprint = true;
    core.stepCamera(in, 5.0);
    assert(Near(core.pose().y - sy, 2.0));

    // Screen open pauses movement and look deltas.
    obs.screenOpen = true;
    core.tick(cfg, obs);
    const double pausedY = core.pose().y;
    const float pausedYaw = core.pose().yaw;
    core.stepCamera(in, 0.1);
    core.applyLookDelta(45.0, 20.0);
    assert(Near(core.pose().y, pausedY));
    assert(Near(core.pose().yaw, pausedYaw));
}

void TestLookWrappingAndClamping() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    assert(core.tick(cfg, BaseObs()) == FreecamEvent::Entered);

    core.applyLookDelta(200.0, 120.0);
    assert(Near(core.pose().yaw, -160.0));
    assert(Near(core.pose().pitch, 90.0));

    core.applyLookDelta(0.0, -300.0);
    assert(Near(core.pose().pitch, -90.0));

    // Rejects NaN/Inf.
    const float beforeYaw = core.pose().yaw;
    core.applyLookDelta(std::nan(""), 10.0);
    assert(Near(core.pose().yaw, beforeYaw));
}

void TestStaySneakingLifecycle() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    cfg.staySneaking = true;
    FreecamObservation obs = BaseObs();
    obs.sneaking = true;

    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    assert(core.pose().staySneaking);

    // Toggling staySneaking off mid-freecam immediately releases sneak.
    cfg.staySneaking = false;
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(!core.pose().staySneaking);

    // Entering while standing never forces sneak.
    cfg.enabled = false;
    core.tick(cfg, obs);
    cfg.enabled = true;
    cfg.staySneaking = true;
    obs.sneaking = false;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    assert(!core.pose().staySneaking);
}

void TestDamageDeathWorldChangeDisarm() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    cfg.disableOnDamage = true;

    // Entering with pre-existing hurtTime=2 does not immediately self-disable.
    FreecamObservation obs = BaseObs();
    obs.hurtTime = 2;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    obs.hurtTime = 1;
    assert(core.tick(cfg, obs) == FreecamEvent::None);

    // Rising hurtTime exits and disarms until toggled.
    obs.hurtTime = 10;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedDamage);
    assert(!core.active());
    assert(core.disarmedUntilToggle());

    obs.hurtTime = 0;
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(!core.active());

    // Cycling off and back on re-arms.
    cfg.enabled = false;
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(!core.disarmedUntilToggle());
    cfg.enabled = true;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);

    // Health drop also triggers disableOnDamage.
    obs.health = 18.0f;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedDamage);
    assert(core.disarmedUntilToggle());

    // Reset clears disarm by default; preserveDisarm=true keeps it across world resets.
    core.reset();
    assert(!core.disarmedUntilToggle());
    cfg.disableOnDamage = true;
    obs.hurtTime = 0;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    obs.hurtTime = 10;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedDamage);
    assert(core.disarmedUntilToggle());
    core.reset(true);
    assert(core.disarmedUntilToggle());
    core.reset(false);
    assert(!core.disarmedUntilToggle());
    obs.hurtTime = 0;
    cfg.disableOnDamage = false;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    obs.health = 12.0f;
    obs.hurtTime = 9;
    obs.playerX = 11.5; // knockback updates body marker
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(Near(core.pose().bodyX, 11.5));

    // Death exits even when disableOnDamage is false.
    obs.health = 0.0f;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedDeath);
    assert(core.disarmedUntilToggle());

    // World change exits and disarms.
    core.reset();
    obs.health = 20.0f;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    obs.worldIdentity = 99;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedWorldChange);
    assert(core.disarmedUntilToggle());

    // Leave world exits and disarms.
    core.reset();
    obs.inWorld = true;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);
    obs.inWorld = false;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedUnmapped);
    assert(core.disarmedUntilToggle());
}

void TestHurtTimeBaselineOnValidTransition() {
    FreecamCore core;
    FreecamConfig cfg;
    cfg.enabled = true;
    cfg.disableOnDamage = true;

    FreecamObservation obs = BaseObs();
    obs.hurtTimeValid = false;
    obs.hurtTime = 0;
    assert(core.tick(cfg, obs) == FreecamEvent::Entered);

    // First valid sample arriving with decaying hurtTime=5 sets baseline instead of exiting.
    obs.hurtTimeValid = true;
    obs.hurtTime = 5;
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(core.active());

    // Continuing decay stays active.
    obs.hurtTime = 4;
    assert(core.tick(cfg, obs) == FreecamEvent::None);
    assert(core.active());

    // A genuine rise above the established baseline triggers ExitedDamage.
    obs.hurtTime = 9;
    assert(core.tick(cfg, obs) == FreecamEvent::ExitedDamage);
    assert(!core.active());
    assert(core.disarmedUntilToggle());
}

std::vector<unsigned char> BuildSyntheticClass(const std::string& methodName,
                                               const std::string& methodDesc,
                                               uint16_t maxStack,
                                               uint16_t maxLocals,
                                               const std::vector<unsigned char>& code,
                                               const std::vector<unsigned char>& codeAttrs = {},
                                               uint16_t codeAttrCount = 0) {
    using namespace cfinject::detail;
    std::vector<unsigned char> cpOut;
    uint16_t cpCount = 1;
    const uint16_t thisUtf = freecam_bc::detail::AppendUtf8(cpOut, cpCount, "test/Synth");
    const uint16_t objUtf = freecam_bc::detail::AppendUtf8(cpOut, cpCount, "java/lang/Object");
    const uint16_t thisCls = freecam_bc::detail::AppendClass(cpOut, cpCount, thisUtf);
    const uint16_t objCls = freecam_bc::detail::AppendClass(cpOut, cpCount, objUtf);
    const uint16_t codeUtf = freecam_bc::detail::AppendUtf8(cpOut, cpCount, "Code");
    const uint16_t mName = freecam_bc::detail::AppendUtf8(cpOut, cpCount, methodName);
    const uint16_t mDesc = freecam_bc::detail::AppendUtf8(cpOut, cpCount, methodDesc);

    std::vector<unsigned char> codeBody;
    PutU2(codeBody, maxStack);
    PutU2(codeBody, maxLocals);
    PutU4(codeBody, static_cast<uint32_t>(code.size()));
    PutBytes(codeBody, code.data(), code.size());
    PutU2(codeBody, 0); // exception_table_length
    PutU2(codeBody, codeAttrCount);
    if (!codeAttrs.empty()) PutBytes(codeBody, codeAttrs.data(), codeAttrs.size());

    std::vector<unsigned char> cls;
    PutU4(cls, 0xcafebabe);
    PutU2(cls, 0);
    PutU2(cls, 52);
    PutU2(cls, cpCount);
    PutBytes(cls, cpOut.data(), cpOut.size());
    PutU2(cls, 0x0021);
    PutU2(cls, thisCls);
    PutU2(cls, objCls);
    PutU2(cls, 0); // interfaces
    PutU2(cls, 0); // fields
    PutU2(cls, 1); // methods
    PutU2(cls, 0x0001); // public
    PutU2(cls, mName);
    PutU2(cls, mDesc);
    PutU2(cls, 1); // method attrs
    PutU2(cls, codeUtf);
    PutU4(cls, static_cast<uint32_t>(codeBody.size()));
    PutBytes(cls, codeBody.data(), codeBody.size());
    PutU2(cls, 0); // class attrs
    return cls;
}

void TestBytecodeZeroMatchAndAlreadyInjected() {
    const std::vector<unsigned char> code = { 0xb1 }; // return
    const std::vector<unsigned char> cls = BuildSyntheticClass("tick", "()V", 1, 1, code);

    // Zero matching methods must fail instead of falsely arming.
    const auto miss = freecam_bc::InjectEntryGuard(
        cls.data(), cls.size(), {"nonexistent"}, {"()V"},
        freecam_bc::EntryGuardKind::ObjectBool,
        "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    assert(!miss.ok);
    assert(!miss.changed);
    assert(!miss.alreadyInjected);
    assert(miss.matchedMethods == 0);

    // First rewrite succeeds and changes the class.
    const auto first = freecam_bc::InjectEntryGuard(
        cls.data(), cls.size(), {"tick"}, {"()V"},
        freecam_bc::EntryGuardKind::ObjectBool,
        "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    assert(first.ok);
    assert(first.changed);
    assert(!first.alreadyInjected);
    assert(first.matchedMethods == 1);
    assert(first.injectedMethods == 1);

    // Second rewrite detects existing guard cleanly without modifying bytes.
    const auto second = freecam_bc::InjectEntryGuard(
        first.bytes.data(), first.bytes.size(), {"tick"}, {"()V"},
        freecam_bc::EntryGuardKind::ObjectBool,
        "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    assert(second.ok);
    assert(!second.changed);
    assert(second.alreadyInjected);
    assert(second.matchedMethods == 1);
}

void TestBytecodeOverflowRejection() {
    // Code attribute near 65535 bytes must reject an 8-byte entry guard.
    std::vector<unsigned char> hugeCode(65530, 0x00);
    hugeCode.back() = 0xb1;
    const std::vector<unsigned char> hugeCls = BuildSyntheticClass("tick", "()V", 1, 1, hugeCode);
    const auto hugeRes = freecam_bc::InjectEntryGuard(
        hugeCls.data(), hugeCls.size(), {"tick"}, {"()V"},
        freecam_bc::EntryGuardKind::ObjectBool,
        "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    assert(!hugeRes.ok);

    // ShiftStackMapForEntry must reject entries == 65535 when adding a branch frame.
    std::vector<unsigned char> smt;
    cfinject::detail::PutU2(smt, 65535);
    cfinject::detail::PutU1(smt, 1); // firstOldDelta = 1 (> 0, triggers entries + 1)
    std::vector<unsigned char> out;
    std::string err;
    assert(!freecam_bc::detail::ShiftStackMapForEntry(smt.data(), smt.size(), 8, true, out, err));
}

void TestBytecodeSwitchInCameraSetup() {
    using namespace cfinject::detail;
    // Construct method:
    //   0: iload_3 (1)
    //   1: ifeq +4 -> 5 (3)
    //   4: return (1)            // expands by +4 bytes -> shifts switch padding!
    //   5: iload_3 (1)
    //   6: tableswitch (pad to 8): default -> 20 (+14), low=0, high=0, case0 -> 20 (+14)
    //  20: return (1)
    std::vector<unsigned char> code = {
        0x1d,                   // 0: iload_3
        0x99, 0x00, 0x04,       // 1: ifeq +4 (target 5)
        0xb1,                   // 4: return
        0x1d,                   // 5: iload_3
        0xaa, 0x00,             // 6: tableswitch + 1 pad byte -> aligned at 8
        0x00, 0x00, 0x00, 0x12, // 8: default = +18 (6 + 18 = 24)
        0x00, 0x00, 0x00, 0x00, // 12: low = 0
        0x00, 0x00, 0x00, 0x00, // 16: high = 0
        0x00, 0x00, 0x00, 0x12, // 20: case 0 = +18 (6 + 18 = 24)
        0xb1                    // 24: return
    };
    const std::string desc = "(Ljava/lang/Object;Ljava/lang/Object;ZZF)V";
    const std::vector<unsigned char> cls = BuildSyntheticClass("setup", desc, 2, 6, code);

    const auto res = freecam_bc::InjectThisBeforeReturns(
        cls.data(), cls.size(), {"setup"},
        &freecam_bc::IsCameraSetupDescriptor,
        "lc/aoko/NativeFreecamHook", "onCameraSetup");
    assert(res.ok);
    assert(res.changed);
    assert(res.injectedMethods == 1);

    // Inspect rewritten Code bytes:
    //  0: iload_3 (1)
    //  1: ifeq +8 -> 9 (3)      [4 expanded by +4 bytes]
    //  4: aload_0; invokestatic; return (5)
    //  9: iload_3 (1)
    // 10: tableswitch (1) + 1 pad byte -> aligned at 12
    // 12: default = +18 (10 + 18 = 28)
    // 24: case 0 = +18 (10 + 18 = 28)
    // 28: aload_0; invokestatic; return (5)  -> total codeLen = 33
    auto findCode = [](const std::vector<unsigned char>& bytes, std::vector<unsigned char>& outCode) {
        using namespace cfinject::detail;
        Reader r(bytes.data(), bytes.size());
        uint32_t magic = 0; uint16_t minor = 0, major = 0, cpCount = 0;
        assert(r.u4(magic) && magic == 0xcafebabe && r.u2(minor) && r.u2(major) && r.u2(cpCount));
        std::vector<CpEntry> cp;
        std::string err;
        assert(ParseConstantPool(r, cpCount, cp, err));
        uint16_t af = 0, tc = 0, sc = 0, ic = 0, fc = 0, mc = 0;
        assert(r.u2(af) && r.u2(tc) && r.u2(sc) && r.u2(ic));
        r.at += ic * 2u;
        assert(r.u2(fc));
        assert(fc == 0);
        assert(r.u2(mc) && mc == 1);
        uint16_t ma = 0, mn = 0, md = 0, mac = 0;
        assert(r.u2(ma) && r.u2(mn) && r.u2(md) && r.u2(mac) && mac == 1);
        uint16_t ani = 0; uint32_t alen = 0;
        assert(r.u2(ani) && r.u4(alen) && Utf8(cp, ani) == "Code");
        uint16_t ms = 0, ml = 0; uint32_t cl = 0;
        assert(r.u2(ms) && r.u2(ml) && r.u4(cl));
        outCode.assign(bytes.data() + r.at, bytes.data() + r.at + cl);
    };
    std::vector<unsigned char> rc;
    findCode(res.bytes, rc);
    assert(rc.size() == 33);
    assert(rc[1] == 0x99 && rc[2] == 0x00 && rc[3] == 0x08);
    assert(rc[4] == 0x2a && rc[5] == 0xb8 && rc[8] == 0xb1);
    assert(rc[10] == 0xaa && rc[11] == 0x00);
    assert(freecam_bc::detail::ReadS4(rc.data(), 12) == 18);
    assert(freecam_bc::detail::ReadS4(rc.data(), 24) == 18);
    assert(rc[28] == 0x2a && rc[29] == 0xb8 && rc[32] == 0xb1);

    // Re-running must recognize the already-injected returns and stay idempotent.
    const auto second = freecam_bc::InjectThisBeforeReturns(
        res.bytes.data(), res.bytes.size(), {"setup"},
        &freecam_bc::IsCameraSetupDescriptor,
        "lc/aoko/NativeFreecamHook", "onCameraSetup");
    assert(second.ok);
    assert(!second.changed);
    assert(second.alreadyInjected);

    // lookupswitch variant.
    std::vector<unsigned char> lcode = {
        0x1d,                   // 0: iload_3
        0x99, 0x00, 0x04,       // 1: ifeq +4 (target 5)
        0xb1,                   // 4: return
        0x1d,                   // 5: iload_3
        0xab, 0x00,             // 6: lookupswitch + 1 pad byte -> aligned at 8
        0x00, 0x00, 0x00, 0x12, // 8: default = +18 (6 + 18 = 24)
        0x00, 0x00, 0x00, 0x01, // 12: npairs = 1
        0x00, 0x00, 0x00, 0x07, // 16: key = 7
        0x00, 0x00, 0x00, 0x12, // 20: offset = +18 (6 + 18 = 24)
        0xb1                    // 24: return
    };
    const std::vector<unsigned char> lcls = BuildSyntheticClass("setup", desc, 2, 6, lcode);
    const auto lres = freecam_bc::InjectThisBeforeReturns(
        lcls.data(), lcls.size(), {"setup"},
        &freecam_bc::IsCameraSetupDescriptor,
        "lc/aoko/NativeFreecamHook", "onCameraSetup");
    assert(lres.ok);
    assert(lres.changed);
    assert(lres.injectedMethods == 1);
    std::vector<unsigned char> lrc;
    findCode(lres.bytes, lrc);
    assert(lrc.size() == 33);
    assert(lrc[10] == 0xab && lrc[11] == 0x00);
    assert(freecam_bc::detail::ReadS4(lrc.data(), 12) == 18);
    assert(freecam_bc::detail::ReadS4(lrc.data(), 20) == 7);
    assert(freecam_bc::detail::ReadS4(lrc.data(), 24) == 18);
    assert(lrc[28] == 0x2a && lrc[29] == 0xb8 && lrc[32] == 0xb1);
}

void TestShiftStackMapVariantsAndJava6() {
    using namespace cfinject::detail;
    std::vector<unsigned char> smt, out;
    std::string err;

    // entries == 0 with addBranchFrame
    PutU2(smt, 0);
    assert(freecam_bc::detail::ShiftStackMapForEntry(smt.data(), smt.size(), 8, true, out, err));
    assert(out.size() == 3 && out[0] == 0 && out[1] == 1 && out[2] == 8);

    // firstOldDelta == 0 with addBranchFrame
    smt.clear(); out.clear();
    PutU2(smt, 1);
    PutU1(smt, 0); // same_frame at 0
    assert(freecam_bc::detail::ShiftStackMapForEntry(smt.data(), smt.size(), 8, true, out, err));
    assert(out.size() == 3 && out[0] == 0 && out[1] == 1 && out[2] == 8);

    // firstOldDelta > 0 with full_frame (255) carrying Uninitialized (tag 8)
    smt.clear(); out.clear();
    PutU2(smt, 1);
    PutU1(smt, 255); PutU2(smt, 5);   // delta 5
    PutU2(smt, 1); PutU1(smt, 8); PutU2(smt, 3); // 1 local: Uninitialized @ 3
    PutU2(smt, 0);                    // 0 stack
    assert(freecam_bc::detail::ShiftStackMapForEntry(smt.data(), smt.size(), 8, true, out, err));
    assert(out[0] == 0 && out[1] == 2 && out[2] == 8); // 2 entries, same_frame @ 8
    assert(out[3] == 255 && out[4] == 0 && out[5] == 4); // delta 5 - 1 = 4
    assert(out[8] == 8 && out[9] == 0 && out[10] == 11); // Uninitialized 3 + 8 = 11

    // RemapStackMapWithOffsetMap relocates Uninitialized (tag 8) past a return expansion.
    freecam_bc::detail::OffsetMap omap;
    omap.oldCodeLen = 10;
    omap.newCodeLen = 14;
    omap.oldStarts = {0, 1, 5};
    omap.newStarts = {0, 5, 9};
    smt.clear(); out.clear();
    PutU2(smt, 1);
    PutU1(smt, 255); PutU2(smt, 5);
    PutU2(smt, 1); PutU1(smt, 8); PutU2(smt, 1);
    PutU2(smt, 0);
    assert(freecam_bc::detail::RemapStackMapWithOffsetMap(smt.data(), smt.size(), omap, out, err));
    assert(out[2] == 255 && out[3] == 0 && out[4] == 9); // 5 -> 9
    assert(out[7] == 8 && out[8] == 0 && out[9] == 5);   // Uninitialized 1 -> 5

    // Return-expansion overflow rejection
    std::vector<unsigned char> hugeCode(65532, 0x00);
    hugeCode.back() = 0xb1;
    const std::string desc = "(Ljava/lang/Object;Ljava/lang/Object;ZZF)V";
    const auto hugeCls = BuildSyntheticClass("setup", desc, 2, 6, hugeCode);
    const auto hugeRes = freecam_bc::InjectThisBeforeReturns(
        hugeCls.data(), hugeCls.size(), {"setup"},
        &freecam_bc::IsCameraSetupDescriptor,
        "lc/aoko/NativeFreecamHook", "onCameraSetup");
    assert(!hugeRes.ok);

    // Java 6 (major == 50) must NOT synthesize StackMapTable when absent.
    auto cls50 = BuildSyntheticClass("tick", "()V", 1, 1, {0xb1});
    cls50[6] = 0x00; cls50[7] = 50;
    const auto res50 = freecam_bc::InjectEntryGuard(
        cls50.data(), cls50.size(), {"tick"}, {"()V"},
        freecam_bc::EntryGuardKind::ObjectBool,
        "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    assert(res50.ok && res50.changed);
    const std::string smtName = "StackMapTable";
    assert(std::search(res50.bytes.begin(), res50.bytes.end(),
                       smtName.begin(), smtName.end()) == res50.bytes.end());
}

void TestDescriptorMatcherAndHelperClass() {
    assert(freecam_bc::IsCameraSetupDescriptor(
        "(Lnet/minecraft/world/level/BlockGetter;Lnet/minecraft/world/entity/Entity;ZZF)V"));
    assert(freecam_bc::IsCameraSetupDescriptor(
        "(Lnet/minecraft/class_1922;Lnet/minecraft/class_1297;ZZF)V"));
    assert(!freecam_bc::IsCameraSetupDescriptor("(FF)V"));
    assert(freecam_bc::IsCameraAlignDescriptor("(F)V"));
    assert(!freecam_bc::IsCameraAlignDescriptor("(FF)V"));
    assert(!freecam_bc::IsCameraSetupDescriptor("(Ljava/lang/Object;ZZF)V"));

    const std::vector<unsigned char> cls = freecam_bc::BuildNativeFreecamCallbackClass();
    assert(cls.size() > 120);
    assert(cls[0] == 0xca && cls[1] == 0xfe && cls[2] == 0xba && cls[3] == 0xbe);
    assert(cls[6] == 0x00 && cls[7] == 52);
}

bool ReadFileBytes(const char* path, std::vector<unsigned char>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool WriteFileBytes(const char* path, const std::vector<unsigned char>& data) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return out.good();
}

int RunRewriteCli(const std::string& mode, const char* inPath, const char* outPath) {
    if (mode == "helper") {
        std::vector<unsigned char> cls = freecam_bc::BuildNativeFreecamCallbackClass(inPath);
        return WriteFileBytes(outPath, cls) ? 0 : 2;
    }

    std::vector<unsigned char> input;
    if (!ReadFileBytes(inPath, input)) {
        std::fprintf(stderr, "failed to read %s\n", inPath);
        return 2;
    }

    freecam_bc::RewriteResult res;
    if (mode == "turnD") {
        res = freecam_bc::InjectEntryGuard(
            input.data(), input.size(), {"turn"}, {"(DD)V"},
            freecam_bc::EntryGuardKind::ObjectDoubleDoubleBool,
            "lc/aoko/NativeFreecamHook", "onEntityTurnD");
    } else if (mode == "turnF") {
        res = freecam_bc::InjectEntryGuard(
            input.data(), input.size(), {"setAngles"}, {"(FF)V"},
            freecam_bc::EntryGuardKind::ObjectFloatFloatBool,
            "lc/aoko/NativeFreecamHook", "onEntityTurnF");
    } else if (mode == "input") {
        res = freecam_bc::InjectEntryGuard(
            input.data(), input.size(), {"tick"}, {"()V", "(ZF)V"},
            freecam_bc::EntryGuardKind::ObjectBool,
            "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    } else if (mode == "camera") {
        res = freecam_bc::InjectThisBeforeReturns(
            input.data(), input.size(), {"setup", "update"},
            &freecam_bc::IsCameraSetupDescriptor,
            "lc/aoko/NativeFreecamHook", "onCameraSetup");
        if (!res.ok && res.matchedMethods == 0) {
            res = freecam_bc::InjectThisBeforeReturns(
                input.data(), input.size(), {"alignWithEntity"},
                &freecam_bc::IsCameraAlignDescriptor,
                "lc/aoko/NativeFreecamHook", "onCameraSetup");
        }
    } else if (mode == "orient") {
        res = freecam_bc::InjectEntryGuard(
            input.data(), input.size(), {"orientCamera"}, {"(F)V"},
            freecam_bc::EntryGuardKind::VoidCall,
            "lc/aoko/NativeFreecamHook", "onCameraUpdate");
    } else {
        std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
        return 3;
    }

    if (!res.ok || !res.changed || res.injectedMethods < 1) {
        std::fprintf(stderr, "rewrite failed (%s): ok=%d changed=%d injected=%d err=%s\n",
                     mode.c_str(), res.ok, res.changed, res.injectedMethods, res.error.c_str());
        return 4;
    }

    // Re-running on already-rewritten bytecode must be a no-op (idempotent).
    freecam_bc::RewriteResult second;
    if (mode == "turnD") {
        second = freecam_bc::InjectEntryGuard(
            res.bytes.data(), res.bytes.size(), {"turn"}, {"(DD)V"},
            freecam_bc::EntryGuardKind::ObjectDoubleDoubleBool,
            "lc/aoko/NativeFreecamHook", "onEntityTurnD");
    } else if (mode == "turnF") {
        second = freecam_bc::InjectEntryGuard(
            res.bytes.data(), res.bytes.size(), {"setAngles"}, {"(FF)V"},
            freecam_bc::EntryGuardKind::ObjectFloatFloatBool,
            "lc/aoko/NativeFreecamHook", "onEntityTurnF");
    } else if (mode == "input") {
        second = freecam_bc::InjectEntryGuard(
            res.bytes.data(), res.bytes.size(), {"tick"}, {"()V", "(ZF)V"},
            freecam_bc::EntryGuardKind::ObjectBool,
            "lc/aoko/NativeFreecamHook", "onMovementInputTick");
    } else if (mode == "camera") {
        second = freecam_bc::InjectThisBeforeReturns(
            res.bytes.data(), res.bytes.size(), {"setup", "update"},
            &freecam_bc::IsCameraSetupDescriptor,
            "lc/aoko/NativeFreecamHook", "onCameraSetup");
        if (!second.ok && second.matchedMethods == 0) {
            second = freecam_bc::InjectThisBeforeReturns(
                res.bytes.data(), res.bytes.size(), {"alignWithEntity"},
                &freecam_bc::IsCameraAlignDescriptor,
                "lc/aoko/NativeFreecamHook", "onCameraSetup");
        }
    } else if (mode == "orient") {
        second = freecam_bc::InjectEntryGuard(
            res.bytes.data(), res.bytes.size(), {"orientCamera"}, {"(F)V"},
            freecam_bc::EntryGuardKind::VoidCall,
            "lc/aoko/NativeFreecamHook", "onCameraUpdate");
    }
    if (!second.ok || second.changed) {
        std::fprintf(stderr, "idempotency failed (%s): ok=%d changed=%d err=%s\n",
                     mode.c_str(), second.ok, second.changed, second.error.c_str());
        return 5;
    }

    if (!WriteFileBytes(outPath, res.bytes)) {
        std::fprintf(stderr, "failed to write %s\n", outPath);
        return 2;
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 5 && std::strcmp(argv[1], "--rewrite") == 0) {
        return RunRewriteCli(argv[2], argv[3], argv[4]);
    }
    TestEnterAndExit();
    TestThirdPersonFrontFlip();
    TestKinematicsAndDiagonalNormalization();
    TestLookWrappingAndClamping();
    TestStaySneakingLifecycle();
    TestDamageDeathWorldChangeDisarm();
    TestHurtTimeBaselineOnValidTransition();
    TestBytecodeZeroMatchAndAlreadyInjected();
    TestBytecodeOverflowRejection();
    TestBytecodeSwitchInCameraSetup();
    TestShiftStackMapVariantsAndJava6();
    TestDescriptorMatcherAndHelperClass();
    std::printf("[freecam_tests] All tests passed.\n");
    return 0;
}
