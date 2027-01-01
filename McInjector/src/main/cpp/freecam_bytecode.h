#pragma once
// freecam_bytecode.h
// Pure C++11 JVM classfile generator and bytecode rewriter for Freecam hooks.
// Reuses cfinject::detail primitives and reachinject::detail instruction walkers
// while adding:
//   - 4-byte-aligned entry guards (preserves tableswitch/lookupswitch padding)
//   - Automatic StackMapTable synthesis for straight-line Java 7+ methods
//   - Uninitialized (tag 8) verification-type offset relocation
//   - `aload_0; invokestatic helper(Object)V` before every void `return`

#include "classfile_entry_injector.h"
#include "reach_bytecode_injector.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace freecam_bc {

struct RewriteResult {
    bool ok = false;
    bool changed = false;
    bool alreadyInjected = false;
    int matchedMethods = 0;
    int injectedMethods = 0;
    std::string error;
    std::vector<unsigned char> bytes;
};

enum class EntryGuardKind {
    // invokestatic helper()V; nop   (4 bytes, unconditional)
    VoidCall = 0,
    // aload_0; invokestatic helper(Object)Z; ifeq +4; return   (8 bytes)
    ObjectBool,
    // aload_0; dload_1; dload_3; invokestatic helper(Object,D,D)Z; ifeq +6; return; nop; nop   (12 bytes)
    ObjectDoubleDoubleBool,
    // aload_0; fload_1; fload_2; invokestatic helper(Object,F,F)Z; ifeq +6; return; nop; nop   (12 bytes)
    ObjectFloatFloatBool
};

inline bool IsCameraSetupDescriptor(const std::string& desc) {
    // Matches Camera.setup / update across 1.21.x and 26.0-26.2:
    // (L<BlockGetter|Level>;L<Entity>;ZZF)V
    if (desc.size() < 12) return false;
    if (desc[0] != '(' || desc.substr(desc.size() - 5) != "ZZF)V") return false;
    size_t pos = 1;
    for (int arg = 0; arg < 2; ++arg) {
        if (pos >= desc.size() || desc[pos] != 'L') return false;
        const size_t semi = desc.find(';', pos + 1);
        if (semi == std::string::npos || semi == pos + 1) return false;
        pos = semi + 1;
    }
    return pos == desc.size() - 5;
}

inline bool IsCameraAlignDescriptor(const std::string& desc) {
    // Matches Minecraft 26.3+ Camera.alignWithEntity(float).
    return desc == "(F)V";
}

namespace detail {

inline uint16_t AppendUtf8(std::vector<unsigned char>& cpOut, uint16_t& cpCount,
                           const std::string& value) {
    using namespace cfinject::detail;
    const uint16_t index = cpCount++;
    PutU1(cpOut, 1);
    PutU2(cpOut, static_cast<uint16_t>(value.size()));
    PutBytes(cpOut, reinterpret_cast<const unsigned char*>(value.data()), value.size());
    return index;
}

inline uint16_t AppendClass(std::vector<unsigned char>& cpOut, uint16_t& cpCount,
                            uint16_t nameIndex) {
    using namespace cfinject::detail;
    const uint16_t index = cpCount++;
    PutU1(cpOut, 7);
    PutU2(cpOut, nameIndex);
    return index;
}

inline uint16_t AppendNameAndType(std::vector<unsigned char>& cpOut, uint16_t& cpCount,
                                  uint16_t nameIndex, uint16_t descIndex) {
    using namespace cfinject::detail;
    const uint16_t index = cpCount++;
    PutU1(cpOut, 12);
    PutU2(cpOut, nameIndex);
    PutU2(cpOut, descIndex);
    return index;
}

inline uint16_t AppendMethodRef(std::vector<unsigned char>& cpOut, uint16_t& cpCount,
                                uint16_t classIndex, uint16_t natIndex) {
    using namespace cfinject::detail;
    const uint16_t index = cpCount++;
    PutU1(cpOut, 10);
    PutU2(cpOut, classIndex);
    PutU2(cpOut, natIndex);
    return index;
}

inline uint16_t FindUtf8(const std::vector<cfinject::detail::CpEntry>& cp,
                         const std::string& value) {
    for (size_t i = 1; i < cp.size(); ++i) {
        if (cp[i].tag == 1 && cp[i].utf8 == value) return static_cast<uint16_t>(i);
    }
    return 0;
}

inline uint16_t FindClass(const std::vector<cfinject::detail::CpEntry>& cp,
                          const std::string& internalName) {
    for (size_t i = 1; i < cp.size(); ++i) {
        if (cp[i].tag == 7 && cfinject::detail::Utf8(cp, cp[i].a) == internalName) {
            return static_cast<uint16_t>(i);
        }
    }
    return 0;
}

inline uint16_t FindMethodRef(const std::vector<cfinject::detail::CpEntry>& cp,
                              const std::string& owner,
                              const std::string& name,
                              const std::string& desc) {
    for (size_t i = 1; i < cp.size(); ++i) {
        if (cfinject::detail::IsCallbackRef(cp, static_cast<uint16_t>(i), owner, name, desc)) {
            return static_cast<uint16_t>(i);
        }
    }
    return 0;
}

inline bool NameMatches(const std::string& candidate, const std::vector<std::string>& names) {
    for (size_t i = 0; i < names.size(); ++i) {
        if (candidate == names[i]) return true;
    }
    return false;
}

inline bool DescMatches(const std::string& candidate, const std::vector<std::string>& descs) {
    for (size_t i = 0; i < descs.size(); ++i) {
        if (candidate == descs[i]) return true;
    }
    return false;
}

inline uint16_t PrefixLength(EntryGuardKind kind) {
    switch (kind) {
    case EntryGuardKind::VoidCall: return 4;
    case EntryGuardKind::ObjectBool: return 8;
    case EntryGuardKind::ObjectDoubleDoubleBool: return 12;
    case EntryGuardKind::ObjectFloatFloatBool: return 12;
    }
    return 0;
}

inline const char* GuardDesc(EntryGuardKind kind) {
    switch (kind) {
    case EntryGuardKind::VoidCall: return "()V";
    case EntryGuardKind::ObjectBool: return "(Ljava/lang/Object;)Z";
    case EntryGuardKind::ObjectDoubleDoubleBool: return "(Ljava/lang/Object;DD)Z";
    case EntryGuardKind::ObjectFloatFloatBool: return "(Ljava/lang/Object;FF)Z";
    }
    return "()V";
}

inline uint16_t GuardMinStack(EntryGuardKind kind) {
    switch (kind) {
    case EntryGuardKind::VoidCall: return 0;
    case EntryGuardKind::ObjectBool: return 1;
    case EntryGuardKind::ObjectDoubleDoubleBool: return 5;
    case EntryGuardKind::ObjectFloatFloatBool: return 3;
    }
    return 0;
}

inline void EmitEntryPrefix(EntryGuardKind kind, uint16_t methodRef,
                            std::vector<unsigned char>& out) {
    using namespace cfinject::detail;
    switch (kind) {
    case EntryGuardKind::VoidCall:
        PutU1(out, 0xb8); PutU2(out, methodRef); PutU1(out, 0x00);
        break;
    case EntryGuardKind::ObjectBool:
        PutU1(out, 0x2a); // aload_0
        PutU1(out, 0xb8); PutU2(out, methodRef);
        PutU1(out, 0x99); PutU2(out, 0x0004); // ifeq -> offset 8
        PutU1(out, 0xb1); // return
        break;
    case EntryGuardKind::ObjectDoubleDoubleBool:
        PutU1(out, 0x00); PutU1(out, 0x00);   // nop pad to multiple of 4 (before return)
        PutU1(out, 0x2a); // aload_0
        PutU1(out, 0x27); // dload_1
        PutU1(out, 0x29); // dload_3
        PutU1(out, 0xb8); PutU2(out, methodRef);
        PutU1(out, 0x99); PutU2(out, 0x0004); // ifeq -> offset 12
        PutU1(out, 0xb1); // return
        break;
    case EntryGuardKind::ObjectFloatFloatBool:
        PutU1(out, 0x00); PutU1(out, 0x00);   // nop pad to multiple of 4 (before return)
        PutU1(out, 0x2a); // aload_0
        PutU1(out, 0x23); // fload_1
        PutU1(out, 0x24); // fload_2
        PutU1(out, 0xb8); PutU2(out, methodRef);
        PutU1(out, 0x99); PutU2(out, 0x0004); // ifeq -> offset 12
        PutU1(out, 0xb1); // return
        break;
    }
}

inline bool MatchesExistingEntryPrefix(const unsigned char* code, uint32_t codeLen,
                                       EntryGuardKind kind,
                                       const std::vector<cfinject::detail::CpEntry>& cp,
                                       const std::string& owner,
                                       const std::string& callback) {
    const uint16_t prefixLen = PrefixLength(kind);
    if (codeLen < prefixLen) return false;
    uint16_t refOffset = 0;
    switch (kind) {
    case EntryGuardKind::VoidCall:
        if (code[0] != 0xb8 || code[3] != 0x00) return false;
        refOffset = 1;
        break;
    case EntryGuardKind::ObjectBool:
        if (code[0] != 0x2a || code[1] != 0xb8 || code[4] != 0x99 ||
            code[5] != 0x00 || code[6] != 0x04 || code[7] != 0xb1) return false;
        refOffset = 2;
        break;
    case EntryGuardKind::ObjectDoubleDoubleBool:
        if (code[0] != 0x00 || code[1] != 0x00 || code[2] != 0x2a || code[3] != 0x27 ||
            code[4] != 0x29 || code[5] != 0xb8 || code[8] != 0x99 ||
            code[9] != 0x00 || code[10] != 0x04 || code[11] != 0xb1) return false;
        refOffset = 6;
        break;
    case EntryGuardKind::ObjectFloatFloatBool:
        if (code[0] != 0x00 || code[1] != 0x00 || code[2] != 0x2a || code[3] != 0x23 ||
            code[4] != 0x24 || code[5] != 0xb8 || code[8] != 0x99 ||
            code[9] != 0x00 || code[10] != 0x04 || code[11] != 0xb1) return false;
        refOffset = 6;
        break;
    }
    const uint16_t existing = static_cast<uint16_t>((code[refOffset] << 8) | code[refOffset + 1]);
    return cfinject::detail::IsCallbackRef(cp, existing, owner, callback, GuardDesc(kind));
}

inline bool CheckU16Offset(uint32_t value, const char* what, std::string& error) {
    if (value > 0xffffu) {
        error = std::string(what) + " exceeds 16-bit limit";
        return false;
    }
    return true;
}

inline int32_t ReadS4(const unsigned char* code, uint32_t at) {
    return static_cast<int32_t>(
        (static_cast<uint32_t>(code[at]) << 24) |
        (static_cast<uint32_t>(code[at + 1]) << 16) |
        (static_cast<uint32_t>(code[at + 2]) << 8) |
        static_cast<uint32_t>(code[at + 3]));
}

inline bool NextInsnSizeWithSwitch(const unsigned char* code, uint32_t codeLen,
                                   uint32_t pc, uint32_t& size, std::string& error) {
    if (pc >= codeLen) { error = "pc past end of code"; return false; }
    const unsigned char op = code[pc];
    if (op == 0xaa) { // tableswitch
        const uint32_t pad = (pc + 4u) & ~3u;
        if (pad > codeLen || codeLen - pad < 12u) {
            error = "truncated tableswitch header"; return false;
        }
        const int32_t low = ReadS4(code, pad + 4u);
        const int32_t high = ReadS4(code, pad + 8u);
        if (low > high) { error = "invalid tableswitch range"; return false; }
        const uint64_t count = static_cast<uint64_t>(static_cast<int64_t>(high) - static_cast<int64_t>(low) + 1);
        const uint64_t tableBytes = 12u + count * 4u;
        if (tableBytes > codeLen - pad) { error = "truncated tableswitch table"; return false; }
        size = static_cast<uint32_t>((pad - pc) + tableBytes);
        return true;
    }
    if (op == 0xab) { // lookupswitch
        const uint32_t pad = (pc + 4u) & ~3u;
        if (pad > codeLen || codeLen - pad < 8u) {
            error = "truncated lookupswitch header"; return false;
        }
        const int32_t npairs = ReadS4(code, pad + 4u);
        if (npairs < 0) { error = "invalid lookupswitch npairs"; return false; }
        const uint64_t tableBytes = 8u + static_cast<uint64_t>(npairs) * 8u;
        if (tableBytes > codeLen - pad) { error = "truncated lookupswitch table"; return false; }
        size = static_cast<uint32_t>((pad - pc) + tableBytes);
        return true;
    }
    return reachinject::detail::NextInsnSize(code, codeLen, pc, size, error);
}

inline bool CollectInsnStartsWithSwitch(const unsigned char* code, uint32_t codeLen,
                                        std::vector<uint32_t>& starts, std::string& error) {
    starts.clear();
    uint32_t pc = 0;
    while (pc < codeLen) {
        starts.push_back(pc);
        uint32_t size = 0;
        if (!NextInsnSizeWithSwitch(code, codeLen, pc, size, error)) return false;
        pc += size;
    }
    if (pc != codeLen) { error = "instruction walk length mismatch"; return false; }
    return true;
}

struct OffsetMap {
    uint32_t oldCodeLen = 0;
    uint32_t newCodeLen = 0;
    std::vector<uint32_t> oldStarts;
    std::vector<uint32_t> newStarts;

    bool map(uint32_t oldOff, uint32_t& outNewOff, std::string& error) const {
        if (oldOff == oldCodeLen) {
            outNewOff = newCodeLen;
            return true;
        }
        const std::vector<uint32_t>::const_iterator it =
            std::lower_bound(oldStarts.begin(), oldStarts.end(), oldOff);
        if (it == oldStarts.end() || *it != oldOff) {
            error = "offset does not align with instruction boundary";
            return false;
        }
        outNewOff = newStarts[static_cast<size_t>(it - oldStarts.begin())];
        return true;
    }
};

inline bool CopyVerificationTypeShift(cfinject::detail::Reader& r,
                                      std::vector<unsigned char>& out,
                                      uint16_t shift,
                                      const OffsetMap* offsetMap,
                                      std::string& error) {
    using namespace cfinject::detail;
    uint8_t tag = 0;
    if (!r.u1(tag)) { error = "truncated verification type"; return false; }
    PutU1(out, tag);
    if (tag == 7) {
        uint16_t idx = 0;
        if (!r.u2(idx)) { error = "truncated Object verification type"; return false; }
        PutU2(out, idx);
        return true;
    }
    if (tag == 8) {
        uint16_t off = 0;
        if (!r.u2(off)) { error = "truncated Uninitialized verification type"; return false; }
        uint32_t mapped = static_cast<uint32_t>(off) + shift;
        if (offsetMap && !offsetMap->map(off, mapped, error)) return false;
        if (mapped > 0xffffu) { error = "Uninitialized offset overflow"; return false; }
        PutU2(out, static_cast<uint16_t>(mapped));
        return true;
    }
    if (tag > 8) { error = "unknown verification type"; return false; }
    return true;
}

inline bool EmitFrameWithDelta(uint8_t frame, uint32_t newDelta,
                               cfinject::detail::Reader& r,
                               std::vector<unsigned char>& out,
                               uint16_t shift,
                               const OffsetMap* offsetMap,
                               std::string& error) {
    using namespace cfinject::detail;
    if (newDelta > 0xffffu) { error = "stack-map delta overflow"; return false; }
    if (frame <= 63) {
        if (newDelta <= 63) PutU1(out, static_cast<uint8_t>(newDelta));
        else { PutU1(out, 251); PutU2(out, static_cast<uint16_t>(newDelta)); }
        return true;
    }
    if (frame <= 127) {
        if (newDelta <= 63) PutU1(out, static_cast<uint8_t>(64 + newDelta));
        else { PutU1(out, 247); PutU2(out, static_cast<uint16_t>(newDelta)); }
        return CopyVerificationTypeShift(r, out, shift, offsetMap, error);
    }
    if (frame == 247) {
        PutU1(out, 247); PutU2(out, static_cast<uint16_t>(newDelta));
        return CopyVerificationTypeShift(r, out, shift, offsetMap, error);
    }
    if (frame >= 248 && frame <= 251) {
        PutU1(out, frame); PutU2(out, static_cast<uint16_t>(newDelta));
        return true;
    }
    if (frame >= 252 && frame <= 254) {
        PutU1(out, frame); PutU2(out, static_cast<uint16_t>(newDelta));
        const int extras = static_cast<int>(frame) - 251;
        for (int n = 0; n < extras; ++n) {
            if (!CopyVerificationTypeShift(r, out, shift, offsetMap, error)) {
                return false;
            }
        }
        return true;
    }
    if (frame == 255) {
        PutU1(out, 255); PutU2(out, static_cast<uint16_t>(newDelta));
        uint16_t nlocals = 0, nstack = 0;
        if (!r.u2(nlocals)) { error = "truncated full_frame locals"; return false; }
        PutU2(out, nlocals);
        for (uint16_t n = 0; n < nlocals; ++n) {
            if (!CopyVerificationTypeShift(r, out, shift, offsetMap, error)) {
                return false;
            }
        }
        if (!r.u2(nstack)) { error = "truncated full_frame stack"; return false; }
        PutU2(out, nstack);
        for (uint16_t n = 0; n < nstack; ++n) {
            if (!CopyVerificationTypeShift(r, out, shift, offsetMap, error)) {
                return false;
            }
        }
        return true;
    }
    error = "reserved stack-map frame type";
    return false;
}

inline bool ReadFrameDelta(uint8_t frame, cfinject::detail::Reader& r,
                           uint32_t& outDelta, std::string& error) {
    if (frame <= 63) { outDelta = frame; return true; }
    if (frame <= 127) { outDelta = static_cast<uint32_t>(frame - 64); return true; }
    if (frame == 247 || frame >= 248) {
        uint16_t d = 0;
        if (!r.u2(d)) { error = "truncated stack-map delta"; return false; }
        outDelta = d;
        return true;
    }
    error = "reserved stack-map frame type";
    return false;
}

inline bool ShiftStackMapForEntry(const unsigned char* data, size_t len,
                                  uint16_t prefixLen, bool addBranchFrame,
                                  std::vector<unsigned char>& out,
                                  std::string& error) {
    using namespace cfinject::detail;
    Reader r(data, len);
    uint16_t entries = 0;
    if (!r.u2(entries)) { error = "truncated StackMapTable"; return false; }

    if (entries == 0) {
        if (r.at != len) { error = "StackMapTable length mismatch"; return false; }
        if (addBranchFrame) {
            PutU2(out, 1);
            PutU1(out, static_cast<uint8_t>(prefixLen)); // same_frame at prefixLen
        } else {
            PutU2(out, 0);
        }
        return true;
    }

    uint8_t firstFrame = 0;
    if (!r.u1(firstFrame)) { error = "truncated first stack-map frame"; return false; }
    uint32_t firstOldDelta = 0;
    if (!ReadFrameDelta(firstFrame, r, firstOldDelta, error)) return false;

    if (addBranchFrame) {
        if (firstOldDelta == 0) {
            PutU2(out, entries);
            if (!EmitFrameWithDelta(firstFrame, prefixLen, r, out, prefixLen, nullptr, error)) {
                return false;
            }
        } else {
            if (entries == 0xffffu) {
                error = "StackMapTable entry count overflow";
                return false;
            }
            PutU2(out, static_cast<uint16_t>(entries + 1));
            PutU1(out, static_cast<uint8_t>(prefixLen)); // same_frame at prefixLen
            if (!EmitFrameWithDelta(firstFrame, firstOldDelta - 1, r, out, prefixLen, nullptr, error)) {
                return false;
            }
        }
    } else {
        PutU2(out, entries);
        if (!EmitFrameWithDelta(firstFrame, firstOldDelta + prefixLen, r, out, prefixLen, nullptr, error)) {
            return false;
        }
    }

    for (uint16_t i = 1; i < entries; ++i) {
        uint8_t frame = 0;
        if (!r.u1(frame)) { error = "truncated stack-map frame"; return false; }
        uint32_t delta = 0;
        if (!ReadFrameDelta(frame, r, delta, error)) return false;
        if (!EmitFrameWithDelta(frame, delta, r, out, prefixLen, nullptr, error)) {
            return false;
        }
    }

    if (r.at != len) { error = "StackMapTable length mismatch"; return false; }
    return true;
}

inline bool RemapStackMapWithOffsetMap(const unsigned char* data, size_t len,
                                       const OffsetMap& offsetMap,
                                       std::vector<unsigned char>& out,
                                       std::string& error) {
    using namespace cfinject::detail;
    Reader r(data, len);
    uint16_t entries = 0;
    if (!r.u2(entries)) { error = "truncated StackMapTable"; return false; }
    PutU2(out, entries);
    uint32_t absOff = 0;
    uint32_t prevNewAbs = 0;
    for (uint16_t i = 0; i < entries; ++i) {
        uint8_t frame = 0;
        if (!r.u1(frame)) { error = "truncated stack-map frame"; return false; }
        uint32_t oldDelta = 0;
        if (!ReadFrameDelta(frame, r, oldDelta, error)) return false;
        absOff = (i == 0) ? oldDelta : (absOff + oldDelta + 1);
        uint32_t newAbs = 0;
        if (!offsetMap.map(absOff, newAbs, error)) return false;
        if (i > 0 && newAbs <= prevNewAbs) {
            error = "stack-map offsets out of order";
            return false;
        }
        const uint32_t newDelta = (i == 0) ? newAbs : (newAbs - prevNewAbs - 1);
        prevNewAbs = newAbs;
        if (!EmitFrameWithDelta(frame, newDelta, r, out, 0, &offsetMap, error)) {
            return false;
        }
    }
    if (r.at != len) { error = "StackMapTable length mismatch"; return false; }
    return true;
}

inline bool RewriteCodeEntryGuard(const unsigned char* data, size_t len,
                                  EntryGuardKind kind,
                                  uint16_t methodRef,
                                  uint16_t stackMapNameIndex,
                                  bool needStackMap,
                                  const std::vector<cfinject::detail::CpEntry>& cp,
                                  const std::string& owner,
                                  const std::string& callback,
                                  std::vector<unsigned char>& out,
                                  bool& changed,
                                  std::string& error) {
    using namespace cfinject::detail;
    Reader r(data, len);
    uint16_t maxStack = 0, maxLocals = 0;
    uint32_t codeLen = 0;
    if (!r.u2(maxStack) || !r.u2(maxLocals) || !r.u4(codeLen) || !r.has(codeLen)) {
        error = "truncated Code attribute"; return false;
    }
    const unsigned char* code = nullptr;
    if (!r.take(codeLen, code)) return false;

    if (MatchesExistingEntryPrefix(code, codeLen, kind, cp, owner, callback)) {
        PutBytes(out, data, len);
        changed = false;
        return true;
    }

    const uint16_t prefixLen = PrefixLength(kind);
    if (codeLen > 65535u - prefixLen) {
        error = "rewritten Code length exceeds 65535";
        return false;
    }
    const uint16_t minStack = GuardMinStack(kind);
    const uint16_t newMaxStack = maxStack < minStack ? minStack : maxStack;
    PutU2(out, newMaxStack);
    PutU2(out, maxLocals);
    PutU4(out, codeLen + prefixLen);
    EmitEntryPrefix(kind, methodRef, out);
    PutBytes(out, code, codeLen);

    uint16_t exCount = 0;
    if (!r.u2(exCount)) { error = "truncated exception table"; return false; }
    PutU2(out, exCount);
    for (uint16_t i = 0; i < exCount; ++i) {
        uint16_t start = 0, end = 0, handler = 0, type = 0;
        if (!r.u2(start) || !r.u2(end) || !r.u2(handler) || !r.u2(type)) {
            error = "truncated exception-table entry"; return false;
        }
        const uint32_t newStart = static_cast<uint32_t>(start) + prefixLen;
        const uint32_t newEnd = static_cast<uint32_t>(end) + prefixLen;
        const uint32_t newHandler = static_cast<uint32_t>(handler) + prefixLen;
        if (!CheckU16Offset(newStart, "exception start_pc", error) ||
            !CheckU16Offset(newEnd, "exception end_pc", error) ||
            !CheckU16Offset(newHandler, "exception handler_pc", error)) {
            return false;
        }
        PutU2(out, static_cast<uint16_t>(newStart));
        PutU2(out, static_cast<uint16_t>(newEnd));
        PutU2(out, static_cast<uint16_t>(newHandler));
        PutU2(out, type);
    }

    uint16_t attrCount = 0;
    if (!r.u2(attrCount)) { error = "truncated Code attribute table"; return false; }

    struct AttrSpan {
        uint16_t nameIndex;
        const unsigned char* body;
        uint32_t len;
    };
    std::vector<AttrSpan> attrs;
    attrs.reserve(attrCount);
    bool hasStackMap = false;
    for (uint16_t i = 0; i < attrCount; ++i) {
        uint16_t nameIndex = 0;
        uint32_t attrLen = 0;
        if (!r.u2(nameIndex) || !r.u4(attrLen) || !r.has(attrLen)) {
            error = "truncated nested Code attribute"; return false;
        }
        const unsigned char* body = nullptr;
        r.take(attrLen, body);
        if (Utf8(cp, nameIndex) == "StackMapTable") hasStackMap = true;
        attrs.push_back({ nameIndex, body, attrLen });
    }
    if (r.at != len) { error = "Code attribute length mismatch"; return false; }

    const bool synthesizeStackMap = needStackMap && !hasStackMap;
    if (synthesizeStackMap && attrCount == 0xffffu) {
        error = "Code attribute count overflow";
        return false;
    }
    PutU2(out, static_cast<uint16_t>(attrCount + (synthesizeStackMap ? 1 : 0)));

    for (size_t i = 0; i < attrs.size(); ++i) {
        const std::string& name = Utf8(cp, attrs[i].nameIndex);
        std::vector<unsigned char> shifted;
        if (name == "LineNumberTable") {
            Reader ar(attrs[i].body, attrs[i].len);
            uint16_t count = 0;
            if (!ar.u2(count)) { error = "truncated LineNumberTable"; return false; }
            PutU2(shifted, count);
            for (uint16_t j = 0; j < count; ++j) {
                uint16_t start = 0, line = 0;
                if (!ar.u2(start) || !ar.u2(line)) { error = "truncated line entry"; return false; }
                const uint32_t newStart = static_cast<uint32_t>(start) + prefixLen;
                if (!CheckU16Offset(newStart, "LineNumberTable start_pc", error)) return false;
                PutU2(shifted, static_cast<uint16_t>(newStart));
                PutU2(shifted, line);
            }
        } else if (name == "LocalVariableTable" || name == "LocalVariableTypeTable") {
            Reader ar(attrs[i].body, attrs[i].len);
            uint16_t count = 0;
            if (!ar.u2(count)) { error = "truncated local-variable table"; return false; }
            PutU2(shifted, count);
            for (uint16_t j = 0; j < count; ++j) {
                uint16_t start = 0, span = 0, ni = 0, di = 0, slot = 0;
                if (!ar.u2(start) || !ar.u2(span) || !ar.u2(ni) || !ar.u2(di) || !ar.u2(slot)) {
                    error = "truncated local-variable entry"; return false;
                }
                const uint32_t newStart = static_cast<uint32_t>(start) + prefixLen;
                if (!CheckU16Offset(newStart, "local-variable start_pc", error)) return false;
                PutU2(shifted, static_cast<uint16_t>(newStart));
                PutU2(shifted, span);
                PutU2(shifted, ni);
                PutU2(shifted, di);
                PutU2(shifted, slot);
            }
        } else if (name == "StackMapTable") {
            if (!ShiftStackMapForEntry(attrs[i].body, attrs[i].len, prefixLen,
                                       needStackMap, shifted, error)) {
                return false;
            }
        } else {
            PutBytes(shifted, attrs[i].body, attrs[i].len);
        }
        PutU2(out, attrs[i].nameIndex);
        PutU4(out, static_cast<uint32_t>(shifted.size()));
        PutBytes(out, shifted.data(), shifted.size());
    }

    if (synthesizeStackMap) {
        if (stackMapNameIndex == 0) {
            error = "missing StackMapTable utf8 entry"; return false;
        }
        PutU2(out, stackMapNameIndex);
        PutU4(out, 3);
        PutU2(out, 1);                                  // number_of_entries = 1
        PutU1(out, static_cast<uint8_t>(prefixLen));    // same_frame at prefixLen
    }

    changed = true;
    return true;
}

inline bool RewriteCodeBeforeReturns(const unsigned char* data, size_t len,
                                         uint16_t methodRef,
                                         const std::vector<cfinject::detail::CpEntry>& cp,
                                         const std::string& owner,
                                         const std::string& callback,
                                         std::vector<unsigned char>& out,
                                         bool& changed,
                                         std::string& error, bool passThis) {
    using namespace cfinject::detail;
    using reachinject::detail::CollectInsnStarts;
    using reachinject::detail::NextInsnSize;
    // A terminal stack-map frame may have dropped local 0, even for an
    // instance method. Use nop instead of aload_0 for receiver-free callbacks.
    const uint8_t prefix = passThis ? 0x2a : 0x00;
    static const uint16_t kInsertLen = 4;

    Reader r(data, len);
    uint16_t maxStack = 0, maxLocals = 0;
    uint32_t codeLen = 0;
    if (!r.u2(maxStack) || !r.u2(maxLocals) || !r.u4(codeLen) || !r.has(codeLen)) {
        error = "truncated Code attribute"; return false;
    }
    const unsigned char* code = nullptr;
    if (!r.take(codeLen, code)) return false;

    OffsetMap offsetMap;
    offsetMap.oldCodeLen = codeLen;
    if (!CollectInsnStartsWithSwitch(code, codeLen, offsetMap.oldStarts, error)) return false;

    std::vector<uint32_t> returns;
    std::vector<size_t> returnInsnIdx;
    for (size_t i = 0; i < offsetMap.oldStarts.size(); ++i) {
        if (code[offsetMap.oldStarts[i]] == 0xb1) {
            returns.push_back(offsetMap.oldStarts[i]);
            returnInsnIdx.push_back(i);
        }
    }
    if (returns.empty()) { error = "no return instruction to hook"; return false; }

    bool already = true;
    for (size_t i = 0; i < returns.size(); ++i) {
        const size_t idx = returnInsnIdx[i];
        if (idx < 2 ||
            offsetMap.oldStarts[idx - 2] != returns[i] - 4 ||
            offsetMap.oldStarts[idx - 1] != returns[i] - 3 ||
            code[returns[i] - 4] != prefix || code[returns[i] - 3] != 0xb8) {
            already = false; break;
        }
        const uint16_t existing = static_cast<uint16_t>(
            (code[returns[i] - 2] << 8) | code[returns[i] - 1]);
        if (!IsCallbackRef(cp, existing, owner, callback, passThis ? "(Ljava/lang/Object;)V" : "()V")) {
            already = false; break;
        }
    }
    if (already) {
        PutBytes(out, data, len);
        changed = false;
        return true;
    }

    // Pass 1: compute relocated instruction offsets, re-aligning switch padding.
    offsetMap.newStarts.reserve(offsetMap.oldStarts.size());
    uint64_t newPc = 0;
    for (size_t i = 0; i < offsetMap.oldStarts.size(); ++i) {
        const uint32_t pc = offsetMap.oldStarts[i];
        uint32_t size = 0;
        if (!NextInsnSizeWithSwitch(code, codeLen, pc, size, error)) return false;
        offsetMap.newStarts.push_back(static_cast<uint32_t>(newPc));
        const unsigned char op = code[pc];
        if (op == 0xb1) {
            newPc += kInsertLen + 1u;
        } else if (op == 0xaa) {
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t payload = size - (oldPad - pc);
            const uint64_t newPad = (newPc + 4u) & ~3ull;
            newPc = newPad + payload;
        } else if (op == 0xab) {
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t payload = size - (oldPad - pc);
            const uint64_t newPad = (newPc + 4u) & ~3ull;
            newPc = newPad + payload;
        } else {
            newPc += size;
        }
        if (newPc >= 65536ull) {
            error = "rewritten Code length exceeds 65535";
            return false;
        }
    }
    offsetMap.newCodeLen = static_cast<uint32_t>(newPc);

    // Pass 2: emit rewritten bytecode with relocated branches and switch tables.
    std::vector<unsigned char> newCode;
    newCode.reserve(offsetMap.newCodeLen);
    for (size_t i = 0; i < offsetMap.oldStarts.size(); ++i) {
        const uint32_t pc = offsetMap.oldStarts[i];
        const uint32_t mappedPc = offsetMap.newStarts[i];
        uint32_t size = 0;
        if (!NextInsnSizeWithSwitch(code, codeLen, pc, size, error)) return false;
        const unsigned char op = code[pc];
        if (op == 0xb1) {
            PutU1(newCode, prefix);
            PutU1(newCode, 0xb8); PutU2(newCode, methodRef);
            PutU1(newCode, 0xb1); // return
            continue;
        }
        if (op == 0xaa) { // tableswitch
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t newPad = (mappedPc + 4u) & ~3u;
            PutU1(newCode, 0xaa);
            for (uint32_t p = mappedPc + 1u; p < newPad; ++p) PutU1(newCode, 0x00);
            const int32_t oldDef = ReadS4(code, oldPad);
            const int32_t low = ReadS4(code, oldPad + 4u);
            const int32_t high = ReadS4(code, oldPad + 8u);
            auto emitTarget = [&](int32_t rel) -> bool {
                const int64_t oldTarget = static_cast<int64_t>(pc) + rel;
                if (oldTarget < 0 || oldTarget > static_cast<int64_t>(codeLen)) {
                    error = "switch target out of range"; return false;
                }
                uint32_t newTarget = 0;
                if (!offsetMap.map(static_cast<uint32_t>(oldTarget), newTarget, error)) return false;
                const int32_t newRel = static_cast<int32_t>(newTarget) - static_cast<int32_t>(mappedPc);
                PutU4(newCode, static_cast<uint32_t>(newRel));
                return true;
            };
            if (!emitTarget(oldDef)) return false;
            PutU4(newCode, static_cast<uint32_t>(low));
            PutU4(newCode, static_cast<uint32_t>(high));
            const uint64_t count = static_cast<uint64_t>(static_cast<int64_t>(high) - static_cast<int64_t>(low) + 1);
            for (uint64_t k = 0; k < count; ++k) {
                if (!emitTarget(ReadS4(code, oldPad + 12u + static_cast<uint32_t>(k * 4u)))) return false;
            }
            continue;
        }
        if (op == 0xab) { // lookupswitch
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t newPad = (mappedPc + 4u) & ~3u;
            PutU1(newCode, 0xab);
            for (uint32_t p = mappedPc + 1u; p < newPad; ++p) PutU1(newCode, 0x00);
            const int32_t oldDef = ReadS4(code, oldPad);
            const int32_t npairs = ReadS4(code, oldPad + 4u);
            auto emitTarget = [&](int32_t rel) -> bool {
                const int64_t oldTarget = static_cast<int64_t>(pc) + rel;
                if (oldTarget < 0 || oldTarget > static_cast<int64_t>(codeLen)) {
                    error = "switch target out of range"; return false;
                }
                uint32_t newTarget = 0;
                if (!offsetMap.map(static_cast<uint32_t>(oldTarget), newTarget, error)) return false;
                const int32_t newRel = static_cast<int32_t>(newTarget) - static_cast<int32_t>(mappedPc);
                PutU4(newCode, static_cast<uint32_t>(newRel));
                return true;
            };
            if (!emitTarget(oldDef)) return false;
            PutU4(newCode, static_cast<uint32_t>(npairs));
            for (int32_t k = 0; k < npairs; ++k) {
                const uint32_t pairOff = oldPad + 8u + static_cast<uint32_t>(k) * 8u;
                PutBytes(newCode, code + pairOff, 4); // match key verbatim
                if (!emitTarget(ReadS4(code, pairOff + 4u))) return false;
            }
            continue;
        }
        const bool isS2 = (op >= 0x99 && op <= 0xa8) || op == 0xc6 || op == 0xc7;
        const bool isS4 = (op == 0xc8 || op == 0xc9);
        if (isS2 || isS4) {
            int32_t oldRel = 0;
            if (isS2) oldRel = static_cast<int16_t>((code[pc + 1] << 8) | code[pc + 2]);
            else oldRel = ReadS4(code, pc + 1);
            const int64_t oldTarget = static_cast<int64_t>(pc) + oldRel;
            if (oldTarget < 0 || oldTarget > static_cast<int64_t>(codeLen)) {
                error = "branch target out of range"; return false;
            }
            uint32_t newTarget = 0;
            if (!offsetMap.map(static_cast<uint32_t>(oldTarget), newTarget, error)) return false;
            const int32_t newRel =
                static_cast<int32_t>(newTarget) - static_cast<int32_t>(mappedPc);
            PutU1(newCode, op);
            if (isS2) {
                if (newRel < -32768 || newRel > 32767) { error = "branch offset overflow"; return false; }
                PutU2(newCode, static_cast<uint16_t>(static_cast<int16_t>(newRel)));
            } else {
                PutU4(newCode, static_cast<uint32_t>(newRel));
            }
            continue;
        }
        PutBytes(newCode, code + pc, size);
    }

    const uint16_t safeMaxStack = maxStack < 65535u ? static_cast<uint16_t>(maxStack + 1u) : maxStack;
    PutU2(out, safeMaxStack);
    PutU2(out, maxLocals);
    PutU4(out, static_cast<uint32_t>(newCode.size()));
    PutBytes(out, newCode.data(), newCode.size());

    uint16_t exCount = 0;
    if (!r.u2(exCount)) { error = "truncated exception table"; return false; }
    PutU2(out, exCount);
    for (uint16_t i = 0; i < exCount; ++i) {
        uint16_t start = 0, end = 0, handler = 0, type = 0;
        if (!r.u2(start) || !r.u2(end) || !r.u2(handler) || !r.u2(type)) {
            error = "truncated exception-table entry"; return false;
        }
        uint32_t ns = 0, ne = 0, nh = 0;
        if (!offsetMap.map(start, ns, error) ||
            !offsetMap.map(end, ne, error) ||
            !offsetMap.map(handler, nh, error)) {
            return false;
        }
        if (!CheckU16Offset(ns, "exception start_pc", error) ||
            !CheckU16Offset(ne, "exception end_pc", error) ||
            !CheckU16Offset(nh, "exception handler_pc", error)) {
            return false;
        }
        PutU2(out, static_cast<uint16_t>(ns));
        PutU2(out, static_cast<uint16_t>(ne));
        PutU2(out, static_cast<uint16_t>(nh));
        PutU2(out, type);
    }

    uint16_t attrCount = 0;
    if (!r.u2(attrCount)) { error = "truncated Code attribute table"; return false; }
    PutU2(out, attrCount);
    for (uint16_t i = 0; i < attrCount; ++i) {
        uint16_t nameIndex = 0;
        uint32_t attrLen = 0;
        if (!r.u2(nameIndex) || !r.u4(attrLen) || !r.has(attrLen)) {
            error = "truncated nested Code attribute"; return false;
        }
        const unsigned char* body = nullptr;
        r.take(attrLen, body);
        const std::string& name = Utf8(cp, nameIndex);
        std::vector<unsigned char> shifted;
        if (name == "LineNumberTable") {
            Reader ar(body, attrLen);
            uint16_t count = 0;
            if (!ar.u2(count)) { error = "truncated LineNumberTable"; return false; }
            PutU2(shifted, count);
            for (uint16_t j = 0; j < count; ++j) {
                uint16_t start = 0, line = 0;
                if (!ar.u2(start) || !ar.u2(line)) { error = "truncated line entry"; return false; }
                uint32_t ns = 0;
                if (!offsetMap.map(start, ns, error) ||
                    !CheckU16Offset(ns, "LineNumberTable start_pc", error)) {
                    return false;
                }
                PutU2(shifted, static_cast<uint16_t>(ns));
                PutU2(shifted, line);
            }
        } else if (name == "LocalVariableTable" || name == "LocalVariableTypeTable") {
            Reader ar(body, attrLen);
            uint16_t count = 0;
            if (!ar.u2(count)) { error = "truncated local-variable table"; return false; }
            PutU2(shifted, count);
            for (uint16_t j = 0; j < count; ++j) {
                uint16_t start = 0, span = 0, ni = 0, di = 0, slot = 0;
                if (!ar.u2(start) || !ar.u2(span) || !ar.u2(ni) || !ar.u2(di) || !ar.u2(slot)) {
                    error = "truncated local-variable entry"; return false;
                }
                uint32_t newStart = 0, newEnd = 0;
                if (!offsetMap.map(start, newStart, error) ||
                    !offsetMap.map(static_cast<uint32_t>(start) + span, newEnd, error) ||
                    newEnd < newStart ||
                    !CheckU16Offset(newStart, "local-variable start_pc", error) ||
                    !CheckU16Offset(newEnd - newStart, "local-variable length", error)) {
                    return false;
                }
                PutU2(shifted, static_cast<uint16_t>(newStart));
                PutU2(shifted, static_cast<uint16_t>(newEnd - newStart));
                PutU2(shifted, ni);
                PutU2(shifted, di);
                PutU2(shifted, slot);
            }
        } else if (name == "StackMapTable") {
            if (!RemapStackMapWithOffsetMap(body, attrLen, offsetMap, shifted, error)) {
                return false;
            }
        } else {
            PutBytes(shifted, body, attrLen);
        }
        PutU2(out, nameIndex);
        PutU4(out, static_cast<uint32_t>(shifted.size()));
        PutBytes(out, shifted.data(), shifted.size());
    }
    if (r.at != len) { error = "Code attribute length mismatch"; return false; }
    changed = true;
    return true;
}

template <typename RewriteMethodFn>
inline RewriteResult RewriteClassMethods(const unsigned char* data, size_t len,
                                         const std::string& helperOwner,
                                         const std::string& callbackName,
                                         const std::string& callbackDesc,
                                         bool ensureStackMapUtf8,
                                         RewriteMethodFn rewriteMethod) {
    using namespace cfinject::detail;
    RewriteResult res;
    if (!data || len < 10) { res.error = "class buffer too small"; return res; }
    Reader r(data, len);
    uint32_t magic = 0;
    uint16_t minor = 0, major = 0, cpCount = 0;
    if (!r.u4(magic) || magic != 0xcafebabe ||
        !r.u2(minor) || !r.u2(major) || !r.u2(cpCount) || cpCount == 0) {
        res.error = "invalid class header"; return res;
    }

    const size_t cpStart = r.at;
    std::vector<CpEntry> cp;
    if (!ParseConstantPool(r, cpCount, cp, res.error)) return res;
    const size_t cpEnd = r.at;

    uint16_t newCpCount = cpCount;
    std::vector<unsigned char> extraCp;
    uint16_t methodRef = FindMethodRef(cp, helperOwner, callbackName, callbackDesc);
    if (methodRef == 0) {
        if (static_cast<size_t>(newCpCount) + 6 > 65535) {
            res.error = "constant pool full"; return res;
        }
        uint16_t clsIndex = FindClass(cp, helperOwner);
        if (clsIndex == 0) {
            uint16_t ownerUtf8 = FindUtf8(cp, helperOwner);
            if (ownerUtf8 == 0) ownerUtf8 = AppendUtf8(extraCp, newCpCount, helperOwner);
            clsIndex = AppendClass(extraCp, newCpCount, ownerUtf8);
        }
        uint16_t nameUtf8 = FindUtf8(cp, callbackName);
        if (nameUtf8 == 0) nameUtf8 = AppendUtf8(extraCp, newCpCount, callbackName);
        uint16_t descUtf8 = FindUtf8(cp, callbackDesc);
        if (descUtf8 == 0) descUtf8 = AppendUtf8(extraCp, newCpCount, callbackDesc);
        const uint16_t nat = AppendNameAndType(extraCp, newCpCount, nameUtf8, descUtf8);
        methodRef = AppendMethodRef(extraCp, newCpCount, clsIndex, nat);
    }

    uint16_t stackMapUtf8 = FindUtf8(cp, "StackMapTable");
    if (ensureStackMapUtf8 && major >= 51 && stackMapUtf8 == 0) {
        if (static_cast<size_t>(newCpCount) + 1 > 65535) {
            res.error = "constant pool full"; return res;
        }
        stackMapUtf8 = AppendUtf8(extraCp, newCpCount, "StackMapTable");
    }

    uint16_t accessFlags = 0, thisClass = 0, superClass = 0, ifaceCount = 0;
    if (!r.u2(accessFlags) || !r.u2(thisClass) || !r.u2(superClass) ||
        !r.u2(ifaceCount) || !r.has(ifaceCount * 2u)) {
        res.error = "truncated class header"; return res;
    }
    const size_t bodyStart = cpEnd;
    r.at += ifaceCount * 2u;

    uint16_t fieldCount = 0;
    if (!r.u2(fieldCount)) { res.error = "truncated field count"; return res; }
    for (uint16_t i = 0; i < fieldCount; ++i) {
        uint16_t fa = 0, fn = 0, fd = 0, fac = 0;
        if (!r.u2(fa) || !r.u2(fn) || !r.u2(fd) || !r.u2(fac)) {
            res.error = "truncated field"; return res;
        }
        for (uint16_t j = 0; j < fac; ++j) {
            uint16_t ani = 0;
            uint32_t alen = 0;
            if (!r.u2(ani) || !r.u4(alen) || !r.has(alen)) {
                res.error = "truncated field attribute"; return res;
            }
            r.at += alen;
        }
    }
    const size_t beforeMethods = r.at;

    uint16_t methodCount = 0;
    if (!r.u2(methodCount)) { res.error = "truncated method count"; return res; }

    std::vector<unsigned char> methodsOut;
    PutU2(methodsOut, methodCount);

    for (uint16_t i = 0; i < methodCount; ++i) {
        uint16_t ma = 0, mn = 0, md = 0, mac = 0;
        if (!r.u2(ma) || !r.u2(mn) || !r.u2(md) || !r.u2(mac)) {
            res.error = "truncated method"; return res;
        }
        const std::string& mName = Utf8(cp, mn);
        const std::string& mDesc = Utf8(cp, md);
        const bool isStatic = (ma & 0x0008) != 0;
        const bool isNativeOrAbstract = (ma & 0x0500) != 0;

        PutU2(methodsOut, ma);
        PutU2(methodsOut, mn);
        PutU2(methodsOut, md);
        PutU2(methodsOut, mac);

        for (uint16_t j = 0; j < mac; ++j) {
            uint16_t ani = 0;
            uint32_t alen = 0;
            if (!r.u2(ani) || !r.u4(alen) || !r.has(alen)) {
                res.error = "truncated method attribute"; return res;
            }
            const unsigned char* abody = nullptr;
            r.take(alen, abody);
            if (!isStatic && !isNativeOrAbstract && Utf8(cp, ani) == "Code") {
                std::vector<unsigned char> codeOut;
                bool methodChanged = false;
                bool matched = false;
                if (!rewriteMethod(mName, mDesc, major, methodRef, stackMapUtf8,
                                   cp, abody, alen, codeOut, matched, methodChanged, res.error)) {
                    return res;
                }
                if (matched) {
                    ++res.matchedMethods;
                    if (methodChanged) {
                        res.changed = true;
                        ++res.injectedMethods;
                    }
                    PutU2(methodsOut, ani);
                    PutU4(methodsOut, static_cast<uint32_t>(codeOut.size()));
                    PutBytes(methodsOut, codeOut.data(), codeOut.size());
                    continue;
                }
            }
            PutU2(methodsOut, ani);
            PutU4(methodsOut, alen);
            PutBytes(methodsOut, abody, alen);
        }
    }

    const size_t tailStart = r.at;
    if (tailStart > len) { res.error = "class tail out of bounds"; return res; }

    if (res.matchedMethods == 0) {
        res.ok = false;
        res.error = "no matching methods found";
        return res;
    }

    if (!res.changed) {
        res.ok = true;
        res.alreadyInjected = true;
        res.bytes.assign(data, data + len);
        return res;
    }

    res.bytes.reserve(len + extraCp.size() + 64);
    PutU4(res.bytes, 0xcafebabe);
    PutU2(res.bytes, minor);
    PutU2(res.bytes, major);
    PutU2(res.bytes, newCpCount);
    PutBytes(res.bytes, data + cpStart, cpEnd - cpStart);
    PutBytes(res.bytes, extraCp.data(), extraCp.size());
    PutBytes(res.bytes, data + bodyStart, beforeMethods - bodyStart);
    PutBytes(res.bytes, methodsOut.data(), methodsOut.size());
    PutBytes(res.bytes, data + tailStart, len - tailStart);
    res.ok = true;
    return res;
}

} // namespace detail

inline std::vector<unsigned char> BuildNativeFreecamCallbackClass(
    const std::string& internalName = "lc/aoko/NativeFreecamHook") {
    using namespace cfinject::detail;
    std::vector<unsigned char> cpOut;
    uint16_t cpCount = 1;

    const uint16_t thisUtf8 = detail::AppendUtf8(cpOut, cpCount, internalName);
    const uint16_t objUtf8 = detail::AppendUtf8(cpOut, cpCount, "java/lang/Object");
    const uint16_t thisClass = detail::AppendClass(cpOut, cpCount, thisUtf8);
    const uint16_t objClass = detail::AppendClass(cpOut, cpCount, objUtf8);

    const uint16_t m1Name = detail::AppendUtf8(cpOut, cpCount, "onCameraSetup");
    const uint16_t m1Desc = detail::AppendUtf8(cpOut, cpCount, "(Ljava/lang/Object;)V");
    const uint16_t m2Name = detail::AppendUtf8(cpOut, cpCount, "onEntityTurnD");
    const uint16_t m2Desc = detail::AppendUtf8(cpOut, cpCount, "(Ljava/lang/Object;DD)Z");
    const uint16_t m3Name = detail::AppendUtf8(cpOut, cpCount, "onEntityTurnF");
    const uint16_t m3Desc = detail::AppendUtf8(cpOut, cpCount, "(Ljava/lang/Object;FF)Z");
    const uint16_t m4Name = detail::AppendUtf8(cpOut, cpCount, "onMovementInputTick");
    const uint16_t m4Desc = detail::AppendUtf8(cpOut, cpCount, "(Ljava/lang/Object;)Z");
    const uint16_t m5Name = detail::AppendUtf8(cpOut, cpCount, "onCameraUpdate");
    const uint16_t m5Desc = detail::AppendUtf8(cpOut, cpCount, "()V");

    std::vector<unsigned char> cls;
    PutU4(cls, 0xcafebabe);
    PutU2(cls, 0);
    PutU2(cls, 52); // Java 8 class file
    PutU2(cls, cpCount);
    PutBytes(cls, cpOut.data(), cpOut.size());
    PutU2(cls, 0x0021); // public super
    PutU2(cls, thisClass);
    PutU2(cls, objClass);
    PutU2(cls, 0); // interfaces
    PutU2(cls, 0); // fields
    PutU2(cls, 5); // methods

    const uint16_t names[5] = { m1Name, m2Name, m3Name, m4Name, m5Name };
    const uint16_t descs[5] = { m1Desc, m2Desc, m3Desc, m4Desc, m5Desc };
    for (int i = 0; i < 5; ++i) {
        PutU2(cls, 0x0109); // public static native
        PutU2(cls, names[i]);
        PutU2(cls, descs[i]);
        PutU2(cls, 0); // attributes
    }
    PutU2(cls, 0); // class attributes
    return cls;
}

inline RewriteResult InjectEntryGuard(const unsigned char* data, size_t len,
                                      const std::vector<std::string>& methodNames,
                                      const std::vector<std::string>& acceptedDescs,
                                      EntryGuardKind kind,
                                      const std::string& helperOwner,
                                      const std::string& callbackName) {
    const bool conditional = (kind != EntryGuardKind::VoidCall);
    return detail::RewriteClassMethods(
        data, len, helperOwner, callbackName, detail::GuardDesc(kind), conditional,
        [&](const std::string& mName, const std::string& mDesc,
            uint16_t major, uint16_t methodRef, uint16_t stackMapUtf8,
            const std::vector<cfinject::detail::CpEntry>& cp,
            const unsigned char* abody, uint32_t alen,
            std::vector<unsigned char>& codeOut, bool& matched, bool& methodChanged,
            std::string& error) {
            if (!detail::NameMatches(mName, methodNames) ||
                !detail::DescMatches(mDesc, acceptedDescs)) {
                matched = false;
                return true;
            }
            matched = true;
            return detail::RewriteCodeEntryGuard(
                abody, alen, kind, methodRef, stackMapUtf8,
                conditional && major >= 51, cp, helperOwner, callbackName,
                codeOut, methodChanged, error);
        });
}

inline RewriteResult InjectThisBeforeReturns(const unsigned char* data, size_t len,
                                             const std::vector<std::string>& methodNames,
                                             bool (*descMatcher)(const std::string&),
                                             const std::string& helperOwner,
                                             const std::string& callbackName,
                                             bool passThis = true) {
    return detail::RewriteClassMethods(
        data, len, helperOwner, callbackName, passThis ? "(Ljava/lang/Object;)V" : "()V", false,
        [&](const std::string& mName, const std::string& mDesc,
            uint16_t /*major*/, uint16_t methodRef, uint16_t /*stackMapUtf8*/,
            const std::vector<cfinject::detail::CpEntry>& cp,
            const unsigned char* abody, uint32_t alen,
            std::vector<unsigned char>& codeOut, bool& matched, bool& methodChanged,
            std::string& error) {
            if (!detail::NameMatches(mName, methodNames) ||
                (descMatcher && !descMatcher(mDesc))) {
                matched = false;
                return true;
            }
            matched = true;
            return detail::RewriteCodeBeforeReturns(
                abody, alen, methodRef, cp, helperOwner, callbackName,
                codeOut, methodChanged, error, passThis);
        });
}

} // namespace freecam_bc
