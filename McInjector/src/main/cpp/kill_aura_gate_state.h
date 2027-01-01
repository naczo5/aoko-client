#pragma once

#include <cstdint>
#include <cstring>

#if defined(_WIN32)
#include <windows.h>
#else
#include <atomic>
#endif

// Shared storage primitives for the legacy and modern KillAura
// premotion gates. Windows production uses Interlocked operations directly:
// MinGW-w64 x64 maps them to always-inline compiler/__sync operations, avoiding
// a 64-bit std::atomic/libatomic dependency. Portable test builds use C++11
// std::atomic with the same operations and sequentially consistent ordering.
namespace kill_aura_gate {

static_assert(sizeof(double) == sizeof(std::uint64_t),
    "KillAura gate range requires a 64-bit double");

#if defined(_WIN32)
static_assert(sizeof(LONGLONG) == sizeof(std::uint64_t),
    "KillAura gate requires 64-bit LONGLONG");
static_assert(sizeof(LONG) == sizeof(std::uint32_t),
    "KillAura gate requires 32-bit LONG");

inline LONGLONG ToNative64(std::uint64_t value) {
    LONGLONG result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

inline std::uint64_t FromNative64(LONGLONG value) {
    std::uint64_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

inline LONG ToNative32(std::uint32_t value) {
    LONG result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

inline std::uint32_t FromNative32(LONG value) {
    std::uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}
#endif

class AtomicU64 {
public:
    AtomicU64() : value_(0) {}
    explicit AtomicU64(std::uint64_t value) : value_(0) { Store(value); }

    std::uint64_t Load() {
#if defined(_WIN32)
        return FromNative64(InterlockedCompareExchange64(&value_, 0, 0));
#else
        return value_.load(std::memory_order_seq_cst);
#endif
    }

    void Store(std::uint64_t value) {
#if defined(_WIN32)
        InterlockedExchange64(&value_, ToNative64(value));
#else
        value_.store(value, std::memory_order_seq_cst);
#endif
    }

private:
    AtomicU64(const AtomicU64&);
    AtomicU64& operator=(const AtomicU64&);

#if defined(_WIN32)
    volatile LONGLONG value_;
#else
    std::atomic<std::uint64_t> value_;
#endif
};

class AtomicU32 {
public:
    AtomicU32() : value_(0) {}
    explicit AtomicU32(std::uint32_t value) : value_(0) { Store(value); }

    std::uint32_t Load() {
#if defined(_WIN32)
        return FromNative32(InterlockedCompareExchange(&value_, 0, 0));
#else
        return value_.load(std::memory_order_seq_cst);
#endif
    }

    void Store(std::uint32_t value) {
#if defined(_WIN32)
        InterlockedExchange(&value_, ToNative32(value));
#else
        value_.store(value, std::memory_order_seq_cst);
#endif
    }

    bool CompareExchange(std::uint32_t* expected, std::uint32_t desired) {
#if defined(_WIN32)
        const LONG expectedNative = ToNative32(*expected);
        const LONG observed = InterlockedCompareExchange(
            &value_, ToNative32(desired), expectedNative);
        if (observed == expectedNative) return true;
        *expected = FromNative32(observed);
        return false;
#else
        return value_.compare_exchange_strong(*expected, desired,
            std::memory_order_seq_cst, std::memory_order_seq_cst);
#endif
    }

private:
    AtomicU32(const AtomicU32&);
    AtomicU32& operator=(const AtomicU32&);

#if defined(_WIN32)
    volatile LONG value_;
#else
    std::atomic<std::uint32_t> value_;
#endif
};

// Preserve the double's exact bit pattern while publishing it as one atomic
// 64-bit value. memcpy avoids type-punning and alignment/aliasing undefined
// behavior; no floating-point conversion or range recomputation occurs here.
inline void PublishRangeSq(AtomicU64& target, double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    target.Store(bits);
}

inline double ReadRangeSq(AtomicU64& target) {
    const std::uint64_t bits = target.Load();
    double value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace kill_aura_gate
