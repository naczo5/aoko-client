// Linux x86_64 inline hook implementation using the vendored hde64 decoder.
// Allocates relay stubs and trampolines within +-2 GiB of each target so only
// a 5-byte relative JMP (E9 rel32) is written at the target entry point — this
// fits short GLVND and Vulkan loader dispatch stubs safely.
#include "MinHook.h"
#include "imgui/minhook_src/hde/hde64.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

namespace {

constexpr uintptr_t kMaxRel32Range = 0x70000000ULL;
constexpr size_t kSlotSize = 128;
constexpr size_t kRelayOffset = 0;
constexpr size_t kTrampOffset = 24;
constexpr size_t kTrampCapacity = kSlotSize - kTrampOffset;
constexpr uint8_t kEndbr64[4] = {0xF3, 0x0F, 0x1E, 0xFA};

struct ExecPage {
    uint8_t* base = nullptr;
    size_t size = 0;
    size_t used = 0;
};

struct HookEntry {
    uint8_t* target = nullptr;
    uint8_t* relay = nullptr;
    uint8_t* trampoline = nullptr;
    uint8_t original[5] = {};
    uint8_t patch[5] = {};
    bool enabled = false;
};

std::mutex g_mutex;
bool g_initialized = false;
std::vector<ExecPage> g_pages;
std::vector<HookEntry> g_hooks;

size_t PageSize() {
    static const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    return page ? page : 4096;
}

bool InRel32Range(uintptr_t from, uintptr_t to) {
    intptr_t diff = static_cast<intptr_t>(to - from);
    return diff >= -static_cast<intptr_t>(0x7FFFFF00LL) &&
           diff <= static_cast<intptr_t>(0x7FFFFF00LL);
}

bool SetRangeProtection(void* addr, size_t len, int prot) {
    const uintptr_t page = PageSize();
    const uintptr_t start = reinterpret_cast<uintptr_t>(addr) & ~(page - 1);
    const uintptr_t end = (reinterpret_cast<uintptr_t>(addr) + len + page - 1) & ~(page - 1);
    return mprotect(reinterpret_cast<void*>(start), end - start, prot) == 0;
}

void AtomicPatch16(uint8_t* aligned16, size_t offsetIn16, const uint8_t bytes[5]) {
    uint64_t curLo = __atomic_load_n(reinterpret_cast<uint64_t*>(aligned16), __ATOMIC_RELAXED);
    uint64_t curHi = __atomic_load_n(reinterpret_cast<uint64_t*>(aligned16) + 1, __ATOMIC_RELAXED);
    unsigned char ok = 0;
    do {
        uint8_t buf[16];
        memcpy(buf, &curLo, 8);
        memcpy(buf + 8, &curHi, 8);
        memcpy(buf + offsetIn16, bytes, 5);
        uint64_t nextLo = 0, nextHi = 0;
        memcpy(&nextLo, buf, 8);
        memcpy(&nextHi, buf + 8, 8);
        __asm__ __volatile__(
            "lock cmpxchg16b %1\n\t"
            "sete %0"
            : "=q"(ok), "+m"(*reinterpret_cast<unsigned char(*)[16]>(aligned16)),
              "+a"(curLo), "+d"(curHi)
            : "b"(nextLo), "c"(nextHi)
            : "cc", "memory");
    } while (!ok);
}

bool CanWritePatchAtomically(uint8_t* target) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(target);
    return (addr & 7) <= 3 || (addr & 15) <= 11;
}

void WritePatchBytes(uint8_t* target, const uint8_t bytes[5]) {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(target);
    const size_t offsetInWord = addr & 7;
    const size_t offsetIn16 = addr & 15;
    if (offsetInWord <= 3) {
        uint64_t* word = reinterpret_cast<uint64_t*>(addr & ~static_cast<uintptr_t>(7));
        uint64_t cur = __atomic_load_n(word, __ATOMIC_RELAXED);
        uint8_t buf[8];
        memcpy(buf, &cur, 8);
        memcpy(buf + offsetInWord, bytes, 5);
        uint64_t next = 0;
        memcpy(&next, buf, 8);
        __atomic_store_n(word, next, __ATOMIC_SEQ_CST);
    } else {
        uint8_t* aligned16 = reinterpret_cast<uint8_t*>(addr & ~static_cast<uintptr_t>(15));
        AtomicPatch16(aligned16, offsetIn16, bytes);
    }
    __builtin___clear_cache(reinterpret_cast<char*>(target),
                            reinterpret_cast<char*>(target + 5));
}

void WriteAbsJump(uint8_t* out, uintptr_t dest) {
    // jmp qword ptr [rip + 0]; dq dest
    out[0] = 0xFF;
    out[1] = 0x25;
    out[2] = 0x00;
    out[3] = 0x00;
    out[4] = 0x00;
    out[5] = 0x00;
    memcpy(out + 6, &dest, sizeof(dest));
}

uint8_t* TryMapAt(uintptr_t addr, size_t size) {
    void* mapped = mmap(reinterpret_cast<void*>(addr), size,
                        PROT_READ | PROT_WRITE | PROT_EXEC,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (mapped == MAP_FAILED) return nullptr;
    if (reinterpret_cast<uintptr_t>(mapped) != addr) {
        munmap(mapped, size);
        return nullptr;
    }
    return static_cast<uint8_t*>(mapped);
}

uint8_t* AllocSlotNear(uintptr_t target, ExecPage** outPage = nullptr) {
    for (ExecPage& page : g_pages) {
        if (page.used + kSlotSize <= page.size &&
            InRel32Range(target, reinterpret_cast<uintptr_t>(page.base + page.used)) &&
            InRel32Range(reinterpret_cast<uintptr_t>(page.base + page.used + kSlotSize), target)) {
            uint8_t* slot = page.base + page.used;
            page.used += kSlotSize;
            if (outPage) *outPage = &page;
            return slot;
        }
    }

    const size_t pageSize = PageSize();
    const uintptr_t minAddr = target > kMaxRel32Range ? (target - kMaxRel32Range) : 0x10000ULL;
    const uintptr_t maxAddr = target < (UINTPTR_MAX - kMaxRel32Range)
        ? (target + kMaxRel32Range)
        : (UINTPTR_MAX - pageSize);
    const uintptr_t alignedMin = (minAddr + pageSize - 1) & ~(pageSize - 1);

    FILE* maps = fopen("/proc/self/maps", "r");
    if (!maps) return nullptr;

    uint8_t* allocated = nullptr;
    uintptr_t prevEnd = alignedMin;
    char line[512];
    while (fgets(line, sizeof(line), maps)) {
        unsigned long long segStart = 0, segEnd = 0;
        if (sscanf(line, "%llx-%llx", &segStart, &segEnd) != 2) continue;
        if (segEnd <= prevEnd) continue;
        if (segStart > prevEnd && prevEnd >= alignedMin && prevEnd + pageSize <= maxAddr) {
            // Try the end of the gap if it's below target, or the start if above.
            uintptr_t candidate = prevEnd;
            if (segStart - prevEnd >= pageSize) {
                allocated = TryMapAt(candidate, pageSize);
                if (allocated && InRel32Range(target, reinterpret_cast<uintptr_t>(allocated)) &&
                    InRel32Range(reinterpret_cast<uintptr_t>(allocated + pageSize), target)) {
                    break;
                }
                if (allocated) {
                    munmap(allocated, pageSize);
                    allocated = nullptr;
                }
            }
        }
        if (segEnd > prevEnd) prevEnd = static_cast<uintptr_t>(segEnd);
        if (prevEnd + pageSize > maxAddr) break;
    }
    fclose(maps);

    if (!allocated && prevEnd >= alignedMin && prevEnd + pageSize <= maxAddr) {
        allocated = TryMapAt(prevEnd, pageSize);
        if (allocated && (!InRel32Range(target, reinterpret_cast<uintptr_t>(allocated)) ||
                          !InRel32Range(reinterpret_cast<uintptr_t>(allocated + pageSize), target))) {
            munmap(allocated, pageSize);
            allocated = nullptr;
        }
    }

    if (!allocated) return nullptr;
    ExecPage page;
    page.base = allocated;
    page.size = pageSize;
    page.used = kSlotSize;
    g_pages.push_back(page);
    if (outPage) *outPage = &g_pages.back();
    return allocated;
}

size_t ImmediateSize(uint32_t flags) {
    if (flags & F_IMM64) return 8;
    if (flags & F_IMM32) return 4;
    if (flags & F_IMM16) return 2;
    if (flags & F_IMM8) return 1;
    return 0;
}

bool BuildTrampoline(uint8_t* target, uint8_t* tramp, size_t capacity) {
    size_t inOff = 0;
    size_t outOff = 0;
    memcpy(tramp + outOff, kEndbr64, sizeof(kEndbr64));
    outOff += sizeof(kEndbr64);

    std::vector<uintptr_t> branchTargets;
    bool ended = false;
    while (inOff < 5) {
        hde64s hs{};
        const unsigned int len = hde64_disasm(target + inOff, &hs);
        if (len == 0 || (hs.flags & F_ERROR)) return false;

        const uintptr_t insnAddr = reinterpret_cast<uintptr_t>(target + inOff);
        const uintptr_t nextAddr = insnAddr + len;

        // Relative branches/calls.
        if (hs.flags & F_RELATIVE) {
            int64_t rel = 0;
            if (hs.flags & F_IMM32) rel = static_cast<int32_t>(hs.imm.imm32);
            else if (hs.flags & F_IMM8) rel = static_cast<int8_t>(hs.imm.imm8);
            else return false;

            const uintptr_t dest = static_cast<uintptr_t>(static_cast<int64_t>(nextAddr) + rel);
            branchTargets.push_back(dest);
            if (hs.opcode == 0xE8) {
                // call rel32
                if (outOff + 5 > capacity) return false;
                const uintptr_t outNext = reinterpret_cast<uintptr_t>(tramp + outOff + 5);
                if (!InRel32Range(outNext, dest)) return false;
                tramp[outOff] = 0xE8;
                const int32_t newRel = static_cast<int32_t>(dest - outNext);
                memcpy(tramp + outOff + 1, &newRel, 4);
                outOff += 5;
            } else if (hs.opcode == 0xE9 || hs.opcode == 0xEB) {
                // jmp rel32 / jmp rel8 -> absolute jump in trampoline
                if (outOff + 14 > capacity) return false;
                WriteAbsJump(tramp + outOff, dest);
                outOff += 14;
                ended = true;
            } else if (hs.opcode >= 0x70 && hs.opcode <= 0x7F) {
                // jcc rel8 -> jcc rel32
                if (outOff + 6 > capacity) return false;
                const uintptr_t outNext = reinterpret_cast<uintptr_t>(tramp + outOff + 6);
                if (!InRel32Range(outNext, dest)) return false;
                tramp[outOff] = 0x0F;
                tramp[outOff + 1] = static_cast<uint8_t>(0x80 | (hs.opcode & 0x0F));
                const int32_t newRel = static_cast<int32_t>(dest - outNext);
                memcpy(tramp + outOff + 2, &newRel, 4);
                outOff += 6;
            } else if (hs.opcode == 0x0F && hs.opcode2 >= 0x80 && hs.opcode2 <= 0x8F) {
                // jcc rel32
                if (outOff + 6 > capacity) return false;
                const uintptr_t outNext = reinterpret_cast<uintptr_t>(tramp + outOff + 6);
                if (!InRel32Range(outNext, dest)) return false;
                tramp[outOff] = 0x0F;
                tramp[outOff + 1] = hs.opcode2;
                const int32_t newRel = static_cast<int32_t>(dest - outNext);
                memcpy(tramp + outOff + 2, &newRel, 4);
                outOff += 6;
            } else {
                // loop / jrcxz etc.
                return false;
            }
        } else {
            if (outOff + len > capacity) return false;
            memcpy(tramp + outOff, target + inOff, len);
            // Relocate RIP-relative ModR/M operands (mod == 0 && rm == 5).
            if ((hs.flags & F_MODRM) && hs.modrm_mod == 0 && hs.modrm_rm == 5) {
                const size_t immSize = ImmediateSize(hs.flags);
                if (len < 4 + immSize) return false;
                const size_t dispOff = len - 4 - immSize;
                const uintptr_t dest = static_cast<uintptr_t>(
                    static_cast<int64_t>(nextAddr) + static_cast<int32_t>(hs.disp.disp32));
                const uintptr_t outNext = reinterpret_cast<uintptr_t>(tramp + outOff + len);
                if (!InRel32Range(outNext, dest)) return false;
                const int32_t newDisp = static_cast<int32_t>(dest - outNext);
                memcpy(tramp + outOff + dispOff, &newDisp, 4);
            }
            // Indirect jmp / ret stops fallthrough.
            if (hs.opcode == 0xC3 || hs.opcode == 0xC2 ||
                (hs.opcode == 0xFF && (hs.modrm_reg == 4 || hs.modrm_reg == 5))) {
                ended = true;
            }
            outOff += len;
        }
        inOff += len;
        if (ended) break;
    }

    if (inOff < 5) return false;
    const uintptr_t targetStart = reinterpret_cast<uintptr_t>(target);
    for (uintptr_t dest : branchTargets) {
        if (dest >= targetStart && dest < targetStart + inOff) return false;
    }
    if (!ended) {
        if (outOff + 14 > capacity) return false;
        WriteAbsJump(tramp + outOff, reinterpret_cast<uintptr_t>(target + inOff));
        outOff += 14;
    }
    __builtin___clear_cache(reinterpret_cast<char*>(tramp),
                            reinterpret_cast<char*>(tramp + outOff));
    return true;
}

HookEntry* FindHook(LPVOID pTarget) {
    uint8_t* target = static_cast<uint8_t*>(pTarget);
    for (HookEntry& entry : g_hooks) {
        if (entry.target == target) return &entry;
    }
    return nullptr;
}

MH_STATUS SetHookEnabled(HookEntry& entry, bool enable) {
    if (entry.enabled == enable) return enable ? MH_ERROR_ENABLED : MH_ERROR_DISABLED;
    if (!SetRangeProtection(entry.target, 5, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        return MH_ERROR_MEMORY_PROTECT;
    }
    WritePatchBytes(entry.target, enable ? entry.patch : entry.original);
    // Restore typical .text R+X protection.
    if (!SetRangeProtection(entry.target, 5, PROT_READ | PROT_EXEC)) {
        // Revert patch bytes so target state stays consistent with entry.enabled.
        WritePatchBytes(entry.target, enable ? entry.original : entry.patch);
        return MH_ERROR_MEMORY_PROTECT;
    }
    entry.enabled = enable;
    return MH_OK;
}

} // namespace

extern "C" {

MH_STATUS WINAPI MH_Initialize(VOID) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_initialized) return MH_ERROR_ALREADY_INITIALIZED;
    g_initialized = true;
    return MH_OK;
}

MH_STATUS WINAPI MH_Uninitialize(VOID) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) return MH_ERROR_NOT_INITIALIZED;
    for (HookEntry& entry : g_hooks) {
        if (entry.enabled) SetHookEnabled(entry, false);
    }
    g_hooks.clear();
    // Intentionally keep executable trampoline pages mapped while exiting
    // threads may still finish returning through an original pointer.
    g_initialized = false;
    return MH_OK;
}

MH_STATUS WINAPI MH_CreateHook(LPVOID pTarget, LPVOID pDetour, LPVOID* ppOriginal) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) return MH_ERROR_NOT_INITIALIZED;
    if (!pTarget || !pDetour) return MH_ERROR_UNSUPPORTED_FUNCTION;
    if (FindHook(pTarget)) return MH_ERROR_ALREADY_CREATED;

    uint8_t* target = static_cast<uint8_t*>(pTarget);
    if (!CanWritePatchAtomically(target)) return MH_ERROR_UNSUPPORTED_FUNCTION;
    ExecPage* slotPage = nullptr;
    uint8_t* slot = AllocSlotNear(reinterpret_cast<uintptr_t>(target), &slotPage);
    if (!slot) return MH_ERROR_MEMORY_ALLOC;

    uint8_t* relay = slot + kRelayOffset;
    uint8_t* tramp = slot + kTrampOffset;
    if (!BuildTrampoline(target, tramp, kTrampCapacity)) {
        if (slotPage && slotPage->used >= kSlotSize && slotPage->base + slotPage->used - kSlotSize == slot) {
            slotPage->used -= kSlotSize;
        }
        return MH_ERROR_UNSUPPORTED_FUNCTION;
    }

    memcpy(relay, kEndbr64, sizeof(kEndbr64));
    WriteAbsJump(relay + sizeof(kEndbr64), reinterpret_cast<uintptr_t>(pDetour));
    __builtin___clear_cache(reinterpret_cast<char*>(relay),
                            reinterpret_cast<char*>(relay + 18));

    const uintptr_t patchNext = reinterpret_cast<uintptr_t>(target + 5);
    const uintptr_t relayAddr = reinterpret_cast<uintptr_t>(relay);
    if (!InRel32Range(patchNext, relayAddr)) {
        if (slotPage && slotPage->used >= kSlotSize && slotPage->base + slotPage->used - kSlotSize == slot) {
            slotPage->used -= kSlotSize;
        }
        return MH_ERROR_MEMORY_ALLOC;
    }

    HookEntry entry;
    entry.target = target;
    entry.relay = relay;
    entry.trampoline = tramp;
    memcpy(entry.original, target, 5);
    entry.patch[0] = 0xE9;
    const int32_t rel = static_cast<int32_t>(relayAddr - patchNext);
    memcpy(entry.patch + 1, &rel, 4);
    entry.enabled = false;
    g_hooks.push_back(entry);
    if (ppOriginal) *ppOriginal = tramp;
    return MH_OK;
}

MH_STATUS WINAPI MH_EnableHook(LPVOID pTarget) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) return MH_ERROR_NOT_INITIALIZED;
    if (pTarget == MH_ALL_HOOKS) {
        MH_STATUS last = MH_OK;
        for (HookEntry& entry : g_hooks) {
            if (!entry.enabled) {
                MH_STATUS st = SetHookEnabled(entry, true);
                if (st != MH_OK) last = st;
            }
        }
        return last;
    }
    HookEntry* entry = FindHook(pTarget);
    if (!entry) return MH_ERROR_NOT_CREATED;
    return SetHookEnabled(*entry, true);
}

MH_STATUS WINAPI MH_DisableHook(LPVOID pTarget) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!g_initialized) return MH_ERROR_NOT_INITIALIZED;
    if (pTarget == MH_ALL_HOOKS) {
        MH_STATUS last = MH_OK;
        for (HookEntry& entry : g_hooks) {
            if (entry.enabled) {
                MH_STATUS st = SetHookEnabled(entry, false);
                if (st != MH_OK) last = st;
            }
        }
        return last;
    }
    HookEntry* entry = FindHook(pTarget);
    if (!entry) return MH_ERROR_NOT_CREATED;
    return SetHookEnabled(*entry, false);
}

} // extern "C"
