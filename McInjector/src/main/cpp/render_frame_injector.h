#pragma once

// Structural JVM bytecode rewriters for frame-synchronized render capture.
//
// Reuses the classfile walker and constant-pool helpers in
// classfile_entry_injector.h / freecam_bytecode.h while adding a generic
// straight-line insertion rewriter that preserves 4-byte alignment (switch
// padding), relocates branches/switches/exception tables/line tables/local
// variable tables/StackMapTable (including Uninitialized tag 8 offsets), and
// is idempotent on already-rewritten classes.
//
// Pure C++11 header: no JNI, no OS.

#include "classfile_entry_injector.h"
#include "freecam_bytecode.h"
#include "reach_bytecode_injector.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace render_frame_bc {

static const char* const kHelperOwner = "lc/aoko/RenderFrameHook";
static const char* const kOnRenderLevelName = "onRenderLevel";
static const char* const kOnRenderLevelDesc = "(Ljava/lang/Object;Ljava/lang/Object;F)V";
static const char* const kOnLegacyModernFrameName = "onLegacyModernFrame";
static const char* const kOnLegacyModernFrameDesc = "(Ljava/lang/Object;Ljava/lang/Object;)V";
static const char* const kOnLegacyCameraSetupName = "onLegacyCameraSetup";
static const char* const kOnLegacyCameraSetupDesc = "(F)V";

struct RewriteResult {
    bool ok = false;
    bool changed = false;
    bool alreadyInjected = false;
    int matchedMethods = 0;
    int injectedMethods = 0;
    std::string error;
    std::vector<unsigned char> bytes;
};

namespace detail {

struct InsertionPoint {
    uint32_t oldPc;
    std::vector<unsigned char> bytes; // must be non-empty and length % 4 == 0
    uint16_t minStack;
};

inline void AppendRefLoad(std::vector<unsigned char>& out, uint32_t slot,
                          std::string& error, bool& ok) {
    if (slot <= 3u) {
        out.push_back(static_cast<unsigned char>(0x2au + slot)); // aload_0..3
    } else if (slot <= 255u) {
        out.push_back(0x19u); // aload
        out.push_back(static_cast<unsigned char>(slot));
    } else {
        error = "local index exceeds aload u1 range";
        ok = false;
    }
}

inline void AppendFloatLoad(std::vector<unsigned char>& out, uint32_t slot,
                            std::string& error, bool& ok) {
    if (slot <= 3u) {
        out.push_back(static_cast<unsigned char>(0x22u + slot)); // fload_0..3
    } else if (slot <= 255u) {
        out.push_back(0x17u); // fload
        out.push_back(static_cast<unsigned char>(slot));
    } else {
        error = "local index exceeds fload u1 range";
        ok = false;
    }
}

inline void PadTo4(std::vector<unsigned char>& out) {
    while ((out.size() & 3u) != 0) out.push_back(0x00); // nop
}

inline bool DecodeRefLoad(const unsigned char* code, uint32_t pc, uint32_t codeLen,
                          uint32_t& slot) {
    if (pc >= codeLen) return false;
    const unsigned char op = code[pc];
    if (op >= 0x2au && op <= 0x2du) { // aload_0..3
        slot = static_cast<uint32_t>(op - 0x2au);
        return true;
    }
    if (op == 0x19u && pc + 1u < codeLen) { // aload index
        slot = code[pc + 1u];
        return true;
    }
    return false;
}

inline bool DecodeFloatLoad(const unsigned char* code, uint32_t pc, uint32_t codeLen,
                            uint32_t& slot) {
    if (pc >= codeLen) return false;
    const unsigned char op = code[pc];
    if (op >= 0x22u && op <= 0x25u) { // fload_0..3
        slot = static_cast<uint32_t>(op - 0x22u);
        return true;
    }
    if (op == 0x17u && pc + 1u < codeLen) { // fload index
        slot = code[pc + 1u];
        return true;
    }
    return false;
}

inline bool DecodeStore(const unsigned char* code, uint32_t pc, uint32_t codeLen,
                        unsigned char storeOp, uint32_t& slot) {
    if (pc >= codeLen) return false;
    const unsigned char op = code[pc];
    unsigned char fastLo = 0;
    if (storeOp == 0x3au) fastLo = 0x4bu;      // astore -> astore_0
    else if (storeOp == 0x38u) fastLo = 0x43u; // fstore -> fstore_0
    else return false;
    if (op >= fastLo && op <= static_cast<unsigned char>(fastLo + 3u)) {
        slot = static_cast<uint32_t>(op - fastLo);
        return true;
    }
    if (op == storeOp && pc + 1u < codeLen) {
        slot = code[pc + 1u];
        return true;
    }
    return false;
}

inline bool GetFieldRef(const std::vector<cfinject::detail::CpEntry>& cp,
                        uint16_t ref, std::string* owner, std::string* name,
                        std::string* desc) {
    using namespace cfinject::detail;
    if (ref >= cp.size() || cp[ref].tag != 9) return false;
    const uint16_t cls = cp[ref].a;
    const uint16_t nat = cp[ref].b;
    if (cls >= cp.size() || nat >= cp.size() || cp[cls].tag != 7 ||
        cp[nat].tag != 12) return false;
    if (owner) *owner = Utf8(cp, cp[cls].a);
    if (name) *name = Utf8(cp, cp[nat].a);
    if (desc) *desc = Utf8(cp, cp[nat].b);
    return true;
}

inline bool GetMethodRef(const std::vector<cfinject::detail::CpEntry>& cp,
                         uint16_t ref, std::string* owner, std::string* name,
                         std::string* desc) {
    using namespace cfinject::detail;
    if (ref >= cp.size() || (cp[ref].tag != 10 && cp[ref].tag != 11)) return false;
    const uint16_t cls = cp[ref].a;
    const uint16_t nat = cp[ref].b;
    if (cls >= cp.size() || nat >= cp.size() || cp[cls].tag != 7 ||
        cp[nat].tag != 12) return false;
    if (owner) *owner = Utf8(cp, cp[cls].a);
    if (name) *name = Utf8(cp, cp[nat].a);
    if (desc) *desc = Utf8(cp, cp[nat].b);
    return true;
}

inline uint16_t ReadCodeU2(const unsigned char* code, uint32_t at) {
    return static_cast<uint16_t>((code[at] << 8) | code[at + 1]);
}

inline bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
    if (!needle || !*needle) return false;
    std::string lower(haystack);
    for (size_t i = 0; i < lower.size(); ++i) {
        if (lower[i] >= 'A' && lower[i] <= 'Z') {
            lower[i] = static_cast<char>(lower[i] - 'A' + 'a');
        }
    }
    std::string lowerNeedle(needle);
    for (size_t i = 0; i < lowerNeedle.size(); ++i) {
        if (lowerNeedle[i] >= 'A' && lowerNeedle[i] <= 'Z') {
            lowerNeedle[i] = static_cast<char>(lowerNeedle[i] - 'A' + 'a');
        }
    }
    return lower.find(lowerNeedle) != std::string::npos;
}

inline bool IsEndsWith(const std::string& value, const char* suffix) {
    if (!suffix) return false;
    const size_t n = std::strlen(suffix);
    return value.size() >= n && value.compare(value.size() - n, n, suffix) == 0;
}

// Single-object-argument void descriptor: (L...;)V
inline bool IsSingleObjectVoidDescriptor(const std::string& desc) {
    if (desc.size() < 6 || desc[0] != '(' || desc[1] != 'L') return false;
    const size_t semi = desc.find(';', 2);
    if (semi == std::string::npos) return false;
    return desc.compare(semi + 1, std::string::npos, ")V") == 0;
}

inline bool IsModernRenderLevelDescriptor(const std::string& desc) {
    return desc == "()V" || IsSingleObjectVoidDescriptor(desc);
}

inline bool IsLegacyModernFrameDescriptor(const std::string& desc) {
    if (!IsSingleObjectVoidDescriptor(desc)) return false;
    const size_t semi = desc.find(';', 2);
    if (semi == std::string::npos) return false;
    const std::string arg = desc.substr(2, semi - 2);
    if (arg.find("DeltaTracker") != std::string::npos) return true;
    if (arg.find("RenderTickCounter") != std::string::npos) return true;
    if (arg.find("class_9779") != std::string::npos) return true;
    if (arg.find("class_442") != std::string::npos) return true;
    if (arg.find("Timer") != std::string::npos) return true;
    return false;
}

inline bool IsLegacyCameraSetupDescriptor(const std::string& desc) {
    return desc == "(FI)V";
}

// Checks that a method descriptor is (L...;L...;)V where the second argument
// is a ProjectionType (com.mojang classes are not remapped by Yarn/Mojang).
inline bool IsSetProjectionMatrixDescriptor(const std::string& desc) {
    if (desc.size() < 8 || desc[0] != '(' || desc[desc.size() - 1] != 'V' ||
        desc[desc.size() - 2] != ')') return false;
    size_t pos = 1;
    std::string second;
    for (int arg = 0; arg < 2; ++arg) {
        if (pos >= desc.size() || desc[pos] != 'L') return false;
        const size_t semi = desc.find(';', pos + 1);
        if (semi == std::string::npos || semi == pos + 1) return false;
        if (arg == 1) second = desc.substr(pos + 1, semi - pos - 1);
        pos = semi + 1;
    }
    if (pos != desc.size() - 2) return false;
    return second.find("ProjectionType") != std::string::npos;
}

inline size_t FindInsnIndex(const std::vector<uint32_t>& starts, uint32_t pc) {
    const std::vector<uint32_t>::const_iterator it =
        std::lower_bound(starts.begin(), starts.end(), pc);
    if (it == starts.end() || *it != pc) return static_cast<size_t>(-1);
    return static_cast<size_t>(it - starts.begin());
}

// Generalized version of freecam_bc::detail::RewriteCodeBeforeReturns: insert
// a pre-built blob at arbitrary instruction boundaries and remap every branch,
// switch, exception entry, line/local variable table and StackMapTable.
inline bool RewriteCodeWithInsertions(const unsigned char* data, size_t len,
                                      const std::vector<InsertionPoint>& insertions,
                                      uint16_t methodRef,
                                      const std::vector<cfinject::detail::CpEntry>& cp,
                                      const std::string& owner,
                                      const std::string& callback,
                                      const std::string& callbackDesc,
                                      std::vector<unsigned char>& out,
                                      bool& changed,
                                      std::string& error) {
    using namespace cfinject::detail;
    using freecam_bc::detail::OffsetMap;
    using freecam_bc::detail::CollectInsnStartsWithSwitch;
    using freecam_bc::detail::NextInsnSizeWithSwitch;

    Reader r(data, len);
    uint16_t maxStack = 0, maxLocals = 0;
    uint32_t codeLen = 0;
    if (!r.u2(maxStack) || !r.u2(maxLocals) || !r.u4(codeLen) || !r.has(codeLen)) {
        error = "truncated Code attribute";
        return false;
    }
    const unsigned char* code = nullptr;
    if (!r.take(codeLen, code)) return false;

    std::vector<uint32_t> starts;
    if (!CollectInsnStartsWithSwitch(code, codeLen, starts, error)) return false;

    // Idempotency: our own invokestatic callback already present.
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        if (code[pc] == 0xb8u && pc + 2u < codeLen) {
            const uint16_t ref = ReadCodeU2(code, pc + 1u);
            if (IsCallbackRef(cp, ref, owner, callback, callbackDesc)) {
                PutBytes(out, data, len);
                changed = false;
                return true;
            }
        }
    }

    if (insertions.empty()) {
        error = "no insertion points";
        return false;
    }

    std::vector<int> insertionAt(starts.size(), -1);
    uint16_t newMaxStack = maxStack;
    for (size_t k = 0; k < insertions.size(); ++k) {
        const InsertionPoint& ip = insertions[k];
        if (ip.bytes.empty() || (ip.bytes.size() % 4u) != 0) {
            error = "insertion blob is not 4-byte aligned";
            return false;
        }
        if (ip.oldPc >= codeLen) {
            error = "insertion offset out of range";
            return false;
        }
        const size_t idx = FindInsnIndex(starts, ip.oldPc);
        if (idx == static_cast<size_t>(-1)) {
            error = "insertion offset is not an instruction boundary";
            return false;
        }
        if (insertionAt[idx] != -1) {
            error = "duplicate insertion point";
            return false;
        }
        insertionAt[idx] = static_cast<int>(k);
        if (newMaxStack < ip.minStack) newMaxStack = ip.minStack;
    }

    OffsetMap offsetMap;
    offsetMap.oldCodeLen = codeLen;
    offsetMap.oldStarts = starts;
    offsetMap.newStarts.resize(starts.size());

    // Pass 1: compute relocated instruction offsets. An old instruction
    // boundary that carries an insertion maps to the insertion's start so
    // branches/jump targets enter the hook instead of skipping it.
    uint64_t newPc = 0;
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        if (newPc > 0xffffull) {
            error = "rewritten Code length exceeds 65535";
            return false;
        }
        offsetMap.newStarts[i] = static_cast<uint32_t>(newPc);
        const int insIdx = insertionAt[i];
        if (insIdx >= 0) newPc += insertions[static_cast<size_t>(insIdx)].bytes.size();

        uint32_t size = 0;
        if (!NextInsnSizeWithSwitch(code, codeLen, pc, size, error)) return false;
        const unsigned char op = code[pc];
        if (op == 0xaau || op == 0xabu) {
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t payload = size - (oldPad - pc);
            const uint64_t newPad = (newPc + 4u) & ~3ull;
            newPc = newPad + payload;
        } else {
            newPc += size;
        }
        if (newPc > 0xffffull) {
            error = "rewritten Code length exceeds 65535";
            return false;
        }
    }
    offsetMap.newCodeLen = static_cast<uint32_t>(newPc);

    // Pass 2: emit rewritten code.
    std::vector<unsigned char> newCode;
    newCode.reserve(offsetMap.newCodeLen);
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        const int insIdx = insertionAt[i];
        const uint32_t insLen = insIdx >= 0
            ? static_cast<uint32_t>(insertions[static_cast<size_t>(insIdx)].bytes.size())
            : 0u;
        if (insIdx >= 0) {
            const std::vector<unsigned char>& blob =
                insertions[static_cast<size_t>(insIdx)].bytes;
            PutBytes(newCode, blob.data(), blob.size());
        }
        const uint32_t mappedPc = offsetMap.newStarts[i] + insLen;

        uint32_t size = 0;
        if (!NextInsnSizeWithSwitch(code, codeLen, pc, size, error)) return false;
        const unsigned char op = code[pc];
        if (op == 0xaau || op == 0xabu) {
            const uint32_t oldPad = (pc + 4u) & ~3u;
            const uint32_t newPad = (mappedPc + 4u) & ~3u;
            PutU1(newCode, op);
            for (uint32_t p = mappedPc + 1u; p < newPad; ++p) PutU1(newCode, 0x00);
            auto emitTarget = [&](int32_t rel) -> bool {
                const int64_t oldTarget = static_cast<int64_t>(pc) + rel;
                if (oldTarget < 0 || oldTarget > static_cast<int64_t>(codeLen)) {
                    error = "switch target out of range";
                    return false;
                }
                uint32_t newTarget = 0;
                if (!offsetMap.map(static_cast<uint32_t>(oldTarget), newTarget, error)) {
                    return false;
                }
                const int32_t newRel = static_cast<int32_t>(newTarget) -
                                       static_cast<int32_t>(mappedPc);
                PutU4(newCode, static_cast<uint32_t>(newRel));
                return true;
            };
            if (op == 0xaau) {
                const int32_t oldDef = freecam_bc::detail::ReadS4(code, oldPad);
                const int32_t low = freecam_bc::detail::ReadS4(code, oldPad + 4u);
                const int32_t high = freecam_bc::detail::ReadS4(code, oldPad + 8u);
                if (low > high) {
                    error = "invalid tableswitch range";
                    return false;
                }
                if (!emitTarget(oldDef)) return false;
                PutU4(newCode, static_cast<uint32_t>(low));
                PutU4(newCode, static_cast<uint32_t>(high));
                const uint64_t count = static_cast<uint64_t>(
                    static_cast<int64_t>(high) - static_cast<int64_t>(low) + 1);
                for (uint64_t k = 0; k < count; ++k) {
                    if (!emitTarget(freecam_bc::detail::ReadS4(
                            code, oldPad + 12u + static_cast<uint32_t>(k * 4u)))) {
                        return false;
                    }
                }
            } else {
                const int32_t oldDef = freecam_bc::detail::ReadS4(code, oldPad);
                const int32_t npairs = freecam_bc::detail::ReadS4(code, oldPad + 4u);
                if (npairs < 0) {
                    error = "invalid lookupswitch npairs";
                    return false;
                }
                if (!emitTarget(oldDef)) return false;
                PutU4(newCode, static_cast<uint32_t>(npairs));
                for (int32_t k = 0; k < npairs; ++k) {
                    const uint32_t pairOff = oldPad + 8u + static_cast<uint32_t>(k) * 8u;
                    PutBytes(newCode, code + pairOff, 4); // match key verbatim
                    if (!emitTarget(freecam_bc::detail::ReadS4(code, pairOff + 4u))) {
                        return false;
                    }
                }
            }
            continue;
        }

        const bool isS2 = (op >= 0x99u && op <= 0xa8u) || op == 0xc6u || op == 0xc7u;
        const bool isS4 = (op == 0xc8u || op == 0xc9u);
        if (isS2 || isS4) {
            int32_t oldRel = 0;
            if (isS2) {
                oldRel = static_cast<int16_t>(
                    (static_cast<uint16_t>(code[pc + 1u]) << 8) | code[pc + 2u]);
            } else {
                oldRel = freecam_bc::detail::ReadS4(code, pc + 1u);
            }
            const int64_t oldTarget = static_cast<int64_t>(pc) + oldRel;
            if (oldTarget < 0 || oldTarget > static_cast<int64_t>(codeLen)) {
                error = "branch target out of range";
                return false;
            }
            uint32_t newTarget = 0;
            if (!offsetMap.map(static_cast<uint32_t>(oldTarget), newTarget, error)) {
                return false;
            }
            const int32_t newRel = static_cast<int32_t>(newTarget) -
                                   static_cast<int32_t>(mappedPc);
            PutU1(newCode, op);
            if (isS2) {
                if (newRel < -32768 || newRel > 32767) {
                    error = "branch offset overflow";
                    return false;
                }
                PutU2(newCode, static_cast<uint16_t>(static_cast<int16_t>(newRel)));
            } else {
                PutU4(newCode, static_cast<uint32_t>(newRel));
            }
            continue;
        }
        PutBytes(newCode, code + pc, size);
    }
    if (newCode.size() != offsetMap.newCodeLen) {
        error = "rewritten code length mismatch";
        return false;
    }

    PutU2(out, newMaxStack);
    PutU2(out, maxLocals);
    PutU4(out, static_cast<uint32_t>(newCode.size()));
    PutBytes(out, newCode.data(), newCode.size());

    uint16_t exCount = 0;
    if (!r.u2(exCount)) { error = "truncated exception table"; return false; }
    PutU2(out, exCount);
    for (uint16_t i = 0; i < exCount; ++i) {
        uint16_t start = 0, end = 0, handler = 0, type = 0;
        if (!r.u2(start) || !r.u2(end) || !r.u2(handler) || !r.u2(type)) {
            error = "truncated exception-table entry";
            return false;
        }
        uint32_t ns = 0, ne = 0, nh = 0;
        if (!offsetMap.map(start, ns, error) ||
            !offsetMap.map(end, ne, error) ||
            !offsetMap.map(handler, nh, error)) {
            return false;
        }
        if (!freecam_bc::detail::CheckU16Offset(ns, "exception start_pc", error) ||
            !freecam_bc::detail::CheckU16Offset(ne, "exception end_pc", error) ||
            !freecam_bc::detail::CheckU16Offset(nh, "exception handler_pc", error)) {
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
            error = "truncated nested Code attribute";
            return false;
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
                if (!ar.u2(start) || !ar.u2(line)) {
                    error = "truncated line entry";
                    return false;
                }
                uint32_t ns = 0;
                if (!offsetMap.map(start, ns, error) ||
                    !freecam_bc::detail::CheckU16Offset(ns, "LineNumberTable start_pc", error)) {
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
                if (!ar.u2(start) || !ar.u2(span) || !ar.u2(ni) ||
                    !ar.u2(di) || !ar.u2(slot)) {
                    error = "truncated local-variable entry";
                    return false;
                }
                uint32_t newStart = 0, newEnd = 0;
                if (!offsetMap.map(start, newStart, error) ||
                    !offsetMap.map(static_cast<uint32_t>(start) + span, newEnd, error) ||
                    newEnd < newStart ||
                    !freecam_bc::detail::CheckU16Offset(newStart, "local-variable start_pc", error) ||
                    !freecam_bc::detail::CheckU16Offset(newEnd - newStart, "local-variable length", error)) {
                    return false;
                }
                PutU2(shifted, static_cast<uint16_t>(newStart));
                PutU2(shifted, static_cast<uint16_t>(newEnd - newStart));
                PutU2(shifted, ni);
                PutU2(shifted, di);
                PutU2(shifted, slot);
            }
        } else if (name == "StackMapTable") {
            if (!freecam_bc::detail::RemapStackMapWithOffsetMap(
                    body, attrLen, offsetMap, shifted, error)) {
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

inline bool RewriteModernRenderLevelCode(const unsigned char* data, size_t len,
                                         uint16_t methodRef,
                                         const std::vector<cfinject::detail::CpEntry>& cp,
                                         const std::string& owner,
                                         const std::string& callback,
                                         std::vector<unsigned char>& out,
                                         bool& changed,
                                         std::string& error) {
    using namespace cfinject::detail;
    using freecam_bc::detail::CollectInsnStartsWithSwitch;

    Reader r(data, len);
    uint16_t maxStack = 0, maxLocals = 0;
    uint32_t codeLen = 0;
    if (!r.u2(maxStack) || !r.u2(maxLocals) || !r.u4(codeLen) || !r.has(codeLen)) {
        error = "truncated Code attribute";
        return false;
    }
    const unsigned char* code = nullptr;
    if (!r.take(codeLen, code)) return false;

    std::vector<uint32_t> starts;
    if (!CollectInsnStartsWithSwitch(code, codeLen, starts, error)) return false;

    size_t anchorIdx = static_cast<size_t>(-1);
    uint32_t finalProjSlot = 0;
    for (size_t i = 0; i + 5u < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        if (code[pc] != 0x2au) continue; // aload_0
        if (pc + 1u >= codeLen || code[pc + 1u] != 0xb4u) continue; // getfield
        const uint16_t fieldRef = ReadCodeU2(code, pc + 2u);
        std::string fieldOwner, fieldName, fieldDesc;
        if (!GetFieldRef(cp, fieldRef, &fieldOwner, &fieldName, &fieldDesc)) continue;
        if (fieldDesc.empty() || fieldDesc[0] != 'L') continue;

        // Allow small Mixin-inserted probes between `getfield` and `aload proj;
        // getBuffer(Matrix4f)` and between `getBuffer` and `setProjectionMatrix`.
        const size_t maxBufIdx = std::min(starts.size(), i + 6u);
        bool matched = false;
        for (size_t b = i + 2u; b + 1u < maxBufIdx; ++b) {
            uint32_t projSlot = 0;
            if (!DecodeRefLoad(code, starts[b], codeLen, projSlot)) continue;
            const uint32_t getBufPc = starts[b + 1u];
            if (code[getBufPc] != 0xb6u && code[getBufPc] != 0xb9u) continue; // invokevirtual/interface
            const uint16_t getBufRef = ReadCodeU2(code, getBufPc + 1u);
            std::string getBufOwner, getBufName, getBufDesc;
            if (!GetMethodRef(cp, getBufRef, &getBufOwner, &getBufName, &getBufDesc)) continue;
            if (getBufDesc.compare(0, 21, "(Lorg/joml/Matrix4f;)") != 0) continue;

            const size_t maxSetIdx = std::min(starts.size(), b + 10u);
            for (size_t s = b + 2u; s < maxSetIdx; ++s) {
                const uint32_t setProjPc = starts[s];
                if (code[setProjPc] != 0xb8u) continue; // invokestatic setProjectionMatrix
                const uint16_t setProjRef = ReadCodeU2(code, setProjPc + 1u);
                std::string setOwner, setName, setDesc;
                if (!GetMethodRef(cp, setProjRef, &setOwner, &setName, &setDesc)) continue;
                if (!IsSetProjectionMatrixDescriptor(setDesc)) continue;

                // Ensure projSlot wasn't overwritten between anchor and getBuffer.
                bool slotOverwritten = false;
                for (size_t k = i + 2u; k < b; ++k) {
                    uint32_t stored = 0;
                    if (DecodeStore(code, starts[k], codeLen, 0x3au, stored) &&
                        stored == projSlot) {
                        slotOverwritten = true;
                        break;
                    }
                }
                if (slotOverwritten) continue;

                anchorIdx = i;
                finalProjSlot = projSlot;
                matched = true;
                break;
            }
            if (matched) break;
        }
        if (matched) break;
    }
    if (anchorIdx == static_cast<size_t>(-1)) {
        error = "unable to locate ProjectionMatrixBuffer.getBuffer(Matrix4f) -> setProjectionMatrix anchor";
        return false;
    }
    const uint32_t anchorPc = starts[anchorIdx];

    // Locate finalProjSlot's Matrix4f copy of CameraRenderState.projectionMatrix.
    uint32_t cameraStateSlot = 0;
    bool foundCamera = false;
    for (size_t j = anchorIdx; j-- > 0;) {
        const uint32_t pc = starts[j];
        unsigned char op = code[pc];
        uint32_t storeSlot = 0;
        bool isAstore = false;
        if (op >= 0x4bu && op <= 0x4eu) {
            storeSlot = static_cast<uint32_t>(op - 0x4bu);
            isAstore = true;
        } else if (op == 0x3au && pc + 1u < codeLen) {
            storeSlot = code[pc + 1u];
            isAstore = true;
        }
        if (!isAstore || storeSlot != finalProjSlot) continue;
        if (j < 3u) continue;
        const uint32_t initPc = starts[j - 1u];
        if (code[initPc] != 0xb7u) continue; // invokespecial
        std::string initOwner, initName, initDesc;
        if (!GetMethodRef(cp, ReadCodeU2(code, initPc + 1u), &initOwner, &initName, &initDesc)) {
            continue;
        }
        if (initOwner != "org/joml/Matrix4f" || initName != "<init>") continue;
        const uint32_t fieldPc = starts[j - 2u];
        if (code[fieldPc] != 0xb4u) continue; // getfield
        std::string camFieldOwner, camFieldName, camFieldDesc;
        if (!GetFieldRef(cp, ReadCodeU2(code, fieldPc + 1u),
                         &camFieldOwner, &camFieldName, &camFieldDesc)) {
            continue;
        }
        if (camFieldDesc != "Lorg/joml/Matrix4f;") continue;
        uint32_t camSlot = 0;
        if (!DecodeRefLoad(code, starts[j - 3u], codeLen, camSlot)) continue;
        cameraStateSlot = camSlot;
        foundCamera = true;
        break;
    }
    if (!foundCamera) {
        error = "unable to locate CameraRenderState local for final projection matrix";
        return false;
    }

    // Locate the partial-tick float local. Prefer an explicit worldPartialTicks
    // field / partial-tick method, then fall back to the first float store fed
    // by a float field or float-returning call before the anchor.
    uint32_t partialTicksSlot = 0;
    bool foundPartial = false;
    bool haveFallbackPartial = false;
    uint32_t fallbackPartialSlot = 0;
    for (size_t j = 0; j < anchorIdx; ++j) {
        const uint32_t pc = starts[j];
        uint32_t slot = 0;
        if (!DecodeStore(code, pc, codeLen, 0x38u, slot)) continue; // fstore
        if (j == 0) continue;
        const uint32_t prevPc = starts[j - 1u];
        const unsigned char prevOp = code[prevPc];
        bool named = false;
        bool fallbackQualified = false;
        if (prevOp == 0xb4u) { // getfield
            std::string fo, fn, fd;
            if (GetFieldRef(cp, ReadCodeU2(code, prevPc + 1u), &fo, &fn, &fd) &&
                fd == "F") {
                fallbackQualified = true;
                if (ContainsCaseInsensitive(fn, "partialtick") ||
                    ContainsCaseInsensitive(fn, "partial_tick")) {
                    named = true;
                }
            }
        } else if (prevOp == 0xb6u || prevOp == 0xb7u || prevOp == 0xb8u ||
                   prevOp == 0xb9u || prevOp == 0xbau) {
            std::string mo, mn, md;
            if (GetMethodRef(cp, ReadCodeU2(code, prevPc + 1u), &mo, &mn, &md) &&
                IsEndsWith(md, ")F")) {
                fallbackQualified = true;
                if (ContainsCaseInsensitive(mn, "partialtick") ||
                    ContainsCaseInsensitive(mn, "tickprogress") ||
                    ContainsCaseInsensitive(mn, "gettickdelta") ||
                    ContainsCaseInsensitive(mn, "realtimedeltaticks")) {
                    named = true;
                }
            }
        }
        if (named) {
            partialTicksSlot = slot;
            foundPartial = true;
            break;
        }
        if (fallbackQualified && !haveFallbackPartial) {
            fallbackPartialSlot = slot;
            haveFallbackPartial = true;
        }
    }
    if (!foundPartial && haveFallbackPartial) {
        partialTicksSlot = fallbackPartialSlot;
        foundPartial = true;
    }
    if (!foundPartial) {
        error = "unable to locate partialTicks local";
        return false;
    }

    std::vector<unsigned char> blob;
    bool loadOk = true;
    AppendRefLoad(blob, cameraStateSlot, error, loadOk);
    AppendRefLoad(blob, finalProjSlot, error, loadOk);
    AppendFloatLoad(blob, partialTicksSlot, error, loadOk);
    if (!loadOk) return false;
    PutU1(blob, 0xb8u); // invokestatic lc/aoko/RenderFrameHook.onRenderLevel
    PutU2(blob, methodRef);
    PadTo4(blob);

    std::vector<InsertionPoint> insertions;
    InsertionPoint ip;
    ip.oldPc = anchorPc;
    ip.bytes.swap(blob);
    ip.minStack = 3;
    insertions.push_back(ip);
    return RewriteCodeWithInsertions(data, len, insertions, methodRef, cp, owner,
                                     callback, kOnRenderLevelDesc, out, changed, error);
}

inline bool RewriteBeforeReturnsCode(const unsigned char* data, size_t len,
                                     uint16_t methodRef,
                                     const std::vector<cfinject::detail::CpEntry>& cp,
                                     const std::string& owner,
                                     const std::string& callback,
                                     const std::string& callbackDesc,
                                     const std::vector<unsigned char>& blobTemplate,
                                     uint16_t minStack,
                                     std::vector<unsigned char>& out,
                                     bool& changed,
                                     std::string& error) {
    using namespace cfinject::detail;
    using freecam_bc::detail::CollectInsnStartsWithSwitch;

    Reader r(data, len);
    uint16_t maxStack = 0, maxLocals = 0;
    uint32_t codeLen = 0;
    if (!r.u2(maxStack) || !r.u2(maxLocals) || !r.u4(codeLen) || !r.has(codeLen)) {
        error = "truncated Code attribute";
        return false;
    }
    const unsigned char* code = nullptr;
    if (!r.take(codeLen, code)) return false;

    std::vector<uint32_t> starts;
    if (!CollectInsnStartsWithSwitch(code, codeLen, starts, error)) return false;

    // Idempotency check can run before we require a return instruction only if
    // the class already has the callback; otherwise missing returns is an error.
    bool hasCallback = false;
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        if (code[pc] == 0xb8u && pc + 2u < codeLen &&
            IsCallbackRef(cp, ReadCodeU2(code, pc + 1u), owner, callback, callbackDesc)) {
            hasCallback = true;
            break;
        }
    }

    std::vector<InsertionPoint> insertions;
    for (size_t i = 0; i < starts.size(); ++i) {
        const uint32_t pc = starts[i];
        if (code[pc] != 0xb1u) continue; // return
        InsertionPoint ip;
        ip.oldPc = pc;
        ip.bytes = blobTemplate;
        ip.minStack = minStack;
        insertions.push_back(ip);
    }
    if (insertions.empty() && !hasCallback) {
        error = "no return instruction to hook";
        return false;
    }
    if (insertions.empty()) {
        PutBytes(out, data, len);
        changed = false;
        return true;
    }
    return RewriteCodeWithInsertions(data, len, insertions, methodRef, cp, owner,
                                     callback, callbackDesc, out, changed, error);
}

inline RewriteResult ConvertResult(const freecam_bc::RewriteResult& src) {
    RewriteResult out;
    out.ok = src.ok;
    out.changed = src.changed;
    out.alreadyInjected = src.alreadyInjected;
    out.matchedMethods = src.matchedMethods;
    out.injectedMethods = src.injectedMethods;
    out.error = src.error;
    out.bytes = src.bytes;
    return out;
}

} // namespace detail

// ---------- Public rewriters ----------

// Modern 26.3 GameRenderer.renderLevel()V and 26.1 renderLevel(DeltaTracker)V.
// `methodNames` may be empty to match structurally by descriptor + anchor.
inline RewriteResult InjectModernRenderLevel(
    const unsigned char* data, size_t len,
    const std::vector<std::string>& methodNames,
    const std::string& helperOwner = kHelperOwner,
    const std::string& callbackName = kOnRenderLevelName) {
    using namespace cfinject::detail;
    const std::string callbackDesc = kOnRenderLevelDesc;
    const freecam_bc::RewriteResult res = freecam_bc::detail::RewriteClassMethods(
        data, len, helperOwner, callbackName, callbackDesc, false,
        [&](const std::string& mName, const std::string& mDesc,
            uint16_t /*major*/, uint16_t methodRef, uint16_t /*stackMapUtf8*/,
            const std::vector<CpEntry>& cp,
            const unsigned char* abody, uint32_t alen,
            std::vector<unsigned char>& codeOut, bool& matched, bool& methodChanged,
            std::string& error) -> bool {
            const bool nameOk = methodNames.empty() ||
                freecam_bc::detail::NameMatches(mName, methodNames);
            if (!nameOk || !detail::IsModernRenderLevelDescriptor(mDesc)) {
                matched = false;
                return true;
            }
            matched = true;
            return detail::RewriteModernRenderLevelCode(
                abody, alen, methodRef, cp, helperOwner, callbackName,
                codeOut, methodChanged, error);
        });
    return detail::ConvertResult(res);
}

// Pre-26 modern 1.21.x GameRenderer.renderLevel / renderWorld
// (DeltaTracker/RenderTickCounter)V: hook before every void return.
inline RewriteResult InjectLegacyModernFrame(
    const unsigned char* data, size_t len,
    const std::vector<std::string>& methodNames,
    const std::string& helperOwner = kHelperOwner,
    const std::string& callbackName = kOnLegacyModernFrameName) {
    using namespace cfinject::detail;
    const std::string callbackDesc = kOnLegacyModernFrameDesc;
    const freecam_bc::RewriteResult res = freecam_bc::detail::RewriteClassMethods(
        data, len, helperOwner, callbackName, callbackDesc, false,
        [&](const std::string& mName, const std::string& mDesc,
            uint16_t /*major*/, uint16_t methodRef, uint16_t /*stackMapUtf8*/,
            const std::vector<CpEntry>& cp,
            const unsigned char* abody, uint32_t alen,
            std::vector<unsigned char>& codeOut, bool& matched, bool& methodChanged,
            std::string& error) -> bool {
            const bool nameOk = methodNames.empty() ||
                freecam_bc::detail::NameMatches(mName, methodNames);
            const bool descOk = detail::IsLegacyModernFrameDescriptor(mDesc) ||
                (!methodNames.empty() && nameOk &&
                 detail::IsSingleObjectVoidDescriptor(mDesc));
            if (!(nameOk && descOk)) {
                matched = false;
                return true;
            }
            matched = true;
            std::vector<unsigned char> blob;
            PutU1(blob, 0x2au); // aload_0
            PutU1(blob, 0x2bu); // aload_1 (DeltaTracker)
            PutU1(blob, 0xb8u);
            PutU2(blob, methodRef);
            detail::PadTo4(blob);
            return detail::RewriteBeforeReturnsCode(
                abody, alen, methodRef, cp, helperOwner, callbackName,
                callbackDesc, blob, 2, codeOut, methodChanged, error);
        });
    return detail::ConvertResult(res);
}

// Legacy 1.8.9 EntityRenderer.setupCameraTransform(FI)V / func_78479_a:
// hook before every void return.
inline RewriteResult InjectLegacyCameraSetup(
    const unsigned char* data, size_t len,
    const std::vector<std::string>& methodNames,
    const std::string& helperOwner = kHelperOwner,
    const std::string& callbackName = kOnLegacyCameraSetupName) {
    using namespace cfinject::detail;
    const std::string callbackDesc = kOnLegacyCameraSetupDesc;
    const freecam_bc::RewriteResult res = freecam_bc::detail::RewriteClassMethods(
        data, len, helperOwner, callbackName, callbackDesc, false,
        [&](const std::string& mName, const std::string& mDesc,
            uint16_t /*major*/, uint16_t methodRef, uint16_t /*stackMapUtf8*/,
            const std::vector<CpEntry>& cp,
            const unsigned char* abody, uint32_t alen,
            std::vector<unsigned char>& codeOut, bool& matched, bool& methodChanged,
            std::string& error) -> bool {
            if (!freecam_bc::detail::NameMatches(mName, methodNames) ||
                !detail::IsLegacyCameraSetupDescriptor(mDesc)) {
                matched = false;
                return true;
            }
            matched = true;
            std::vector<unsigned char> blob;
            PutU1(blob, 0x23u); // fload_1 (partialTicks)
            PutU1(blob, 0xb8u);
            PutU2(blob, methodRef);
            detail::PadTo4(blob);
            return detail::RewriteBeforeReturnsCode(
                abody, alen, methodRef, cp, helperOwner, callbackName,
                callbackDesc, blob, 1, codeOut, methodChanged, error);
        });
    return detail::ConvertResult(res);
}

// ---------- Helper class bytes ----------

inline std::vector<unsigned char> BuildRenderFrameHookClass(
    const std::string& internalName = kHelperOwner) {
    using namespace cfinject::detail;
    std::vector<unsigned char> cpOut;
    uint16_t cpCount = 1;

    const uint16_t thisUtf8 = freecam_bc::detail::AppendUtf8(cpOut, cpCount, internalName);
    const uint16_t objUtf8 = freecam_bc::detail::AppendUtf8(cpOut, cpCount, "java/lang/Object");
    const uint16_t thisClass = freecam_bc::detail::AppendClass(cpOut, cpCount, thisUtf8);
    const uint16_t objClass = freecam_bc::detail::AppendClass(cpOut, cpCount, objUtf8);

    const uint16_t m1Name = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnRenderLevelName);
    const uint16_t m1Desc = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnRenderLevelDesc);
    const uint16_t m2Name = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnLegacyModernFrameName);
    const uint16_t m2Desc = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnLegacyModernFrameDesc);
    const uint16_t m3Name = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnLegacyCameraSetupName);
    const uint16_t m3Desc = freecam_bc::detail::AppendUtf8(cpOut, cpCount, kOnLegacyCameraSetupDesc);

    std::vector<unsigned char> cls;
    PutU4(cls, 0xcafebabeu);
    PutU2(cls, 0);    // minor
    PutU2(cls, 52);   // Java 8 class file
    PutU2(cls, cpCount);
    PutBytes(cls, cpOut.data(), cpOut.size());
    PutU2(cls, 0x0031); // public final super
    PutU2(cls, thisClass);
    PutU2(cls, objClass);
    PutU2(cls, 0); // interfaces
    PutU2(cls, 0); // fields
    PutU2(cls, 3); // methods

    const uint16_t names[3] = { m1Name, m2Name, m3Name };
    const uint16_t descs[3] = { m1Desc, m2Desc, m3Desc };
    for (int i = 0; i < 3; ++i) {
        PutU2(cls, 0x0109); // public static native
        PutU2(cls, names[i]);
        PutU2(cls, descs[i]);
        PutU2(cls, 0); // attributes
    }
    PutU2(cls, 0); // class attributes
    return cls;
}

inline bool ValidateRenderFrameHookClass(const std::vector<unsigned char>& bytes,
                                         std::string* errorOut = nullptr) {
    using namespace cfinject::detail;
    std::string ignored;
    std::string& error = errorOut ? *errorOut : ignored;
    error.clear();
    if (bytes.size() < 10) {
        error = "class buffer too small";
        return false;
    }
    Reader r(bytes.data(), bytes.size());
    uint32_t magic = 0;
    uint16_t minor = 0, major = 0, cpCount = 0;
    if (!r.u4(magic) || magic != 0xcafebabeu ||
        !r.u2(minor) || !r.u2(major) || !r.u2(cpCount) || cpCount == 0) {
        error = "invalid class header";
        return false;
    }
    std::vector<CpEntry> cp;
    std::string parseError;
    if (!ParseConstantPool(r, cpCount, cp, parseError)) {
        error = parseError.empty() ? "invalid constant pool" : parseError;
        return false;
    }

    // Every class constant must be the helper itself or java/lang/Object: no
    // Minecraft class references are allowed in this helper.
    uint16_t selfClassIndex = 0;
    uint16_t selfClassNameIndex = 0;
    bool foundObjectClass = false;
    for (size_t i = 1; i < cp.size(); ++i) {
        if (cp[i].tag != 7) continue;
        const std::string& name = Utf8(cp, cp[i].a);
        if (name == "java/lang/Object") {
            foundObjectClass = true;
        } else if (name.compare(0, 7, "lc/aoko") == 0) {
            if (selfClassIndex != 0 && selfClassIndex != i) {
                error = "helper references more than one own class";
                return false;
            }
            selfClassIndex = static_cast<uint16_t>(i);
            selfClassNameIndex = cp[i].a;
        } else {
            error = "helper references a disallowed class: " + name;
            return false;
        }
    }
    if (!foundObjectClass || selfClassIndex == 0 || selfClassNameIndex == 0) {
        error = "helper missing own class or java/lang/Object";
        return false;
    }
    for (size_t i = 1; i < cp.size(); ++i) {
        if (cp[i].tag == 1) {
            if (cp[i].utf8.find("net/minecraft") != std::string::npos ||
                cp[i].utf8.find("net.minecraft") != std::string::npos) {
                error = "helper contains a Minecraft reference";
                return false;
            }
        }
    }

    uint16_t access = 0, thisClass = 0, superClass = 0, ifaceCount = 0;
    if (!r.u2(access) || !r.u2(thisClass) || !r.u2(superClass) ||
        !r.u2(ifaceCount)) {
        error = "truncated class declaration";
        return false;
    }
    if (thisClass != selfClassIndex || superClass == 0 ||
        superClass >= cp.size() || cp[superClass].tag != 7 ||
        Utf8(cp, cp[superClass].a) != "java/lang/Object") {
        error = "helper has unexpected superclass";
        return false;
    }
    if (ifaceCount != 0) {
        error = "helper must not implement interfaces";
        return false;
    }
    uint16_t fieldCount = 0;
    if (!r.u2(fieldCount) || fieldCount != 0) {
        error = "helper must not declare fields";
        return false;
    }
    uint16_t methodCount = 0;
    if (!r.u2(methodCount) || methodCount != 3) {
        error = "helper must declare exactly three native methods";
        return false;
    }
    bool have1 = false, have2 = false, have3 = false;
    for (uint16_t i = 0; i < methodCount; ++i) {
        uint16_t mAccess = 0, mName = 0, mDesc = 0, mAttrs = 0;
        if (!r.u2(mAccess) || !r.u2(mName) || !r.u2(mDesc) || !r.u2(mAttrs)) {
            error = "truncated helper method";
            return false;
        }
        if (mAttrs != 0 || mAccess != 0x0109) {
            error = "helper methods must be public static native without attributes";
            return false;
        }
        const std::string& name = Utf8(cp, mName);
        const std::string& desc = Utf8(cp, mDesc);
        bool known = false;
        if (name == kOnRenderLevelName && desc == kOnRenderLevelDesc) {
            if (have1) known = false; else { have1 = true; known = true; }
        } else if (name == kOnLegacyModernFrameName && desc == kOnLegacyModernFrameDesc) {
            if (have2) known = false; else { have2 = true; known = true; }
        } else if (name == kOnLegacyCameraSetupName && desc == kOnLegacyCameraSetupDesc) {
            if (have3) known = false; else { have3 = true; known = true; }
        }
        if (!known) {
            error = "helper method signature or duplicate is invalid";
            return false;
        }
    }
    uint16_t classAttrs = 0;
    if (!r.u2(classAttrs) || classAttrs != 0 || r.at != bytes.size()) {
        error = "helper class attributes/trailing bytes invalid";
        return false;
    }
    if (!(have1 && have2 && have3)) {
        error = "helper missing required native method";
        return false;
    }
    return true;
}

} // namespace render_frame_bc
