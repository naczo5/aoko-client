#pragma once
// win_sync.h
// The lock both bridges use for their shared globals. MinGW's win32 threads do
// not carry a usable std::mutex, so this is a CRITICAL_SECTION wrapper with the
// std::mutex shape (lock / try_lock / unlock) that LockGuard and TryLockGuard
// drive. Header-only, no JNI, no renderer state.
//
// try_lock reports whether the lock was taken: TryEnterCriticalSection returns
// nonzero on success, so a failed attempt must leave the guard unlocked.

#include <windows.h>

class Mutex {
    CRITICAL_SECTION cs;
public:
    Mutex() { InitializeCriticalSection(&cs); }
    ~Mutex() { DeleteCriticalSection(&cs); }
    void lock() { EnterCriticalSection(&cs); }
    bool try_lock() { return TryEnterCriticalSection(&cs) != 0; }
    void unlock() { LeaveCriticalSection(&cs); }
};

class LockGuard {
    Mutex& m;
public:
    LockGuard(Mutex& m) : m(m) { m.lock(); }
    ~LockGuard() { m.unlock(); }
};

// Never waits: owns_lock() says whether the guarded state may be touched.
class TryLockGuard {
    Mutex& m;
    bool owns;
public:
    TryLockGuard(Mutex& m) : m(m), owns(m.try_lock()) {}
    ~TryLockGuard() { if (owns) m.unlock(); }
    bool owns_lock() const { return owns; }
};
