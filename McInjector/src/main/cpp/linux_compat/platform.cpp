// Linux implementations for the subset of Win32 used by the shared bridges.
// Timer, TLS and socket adapters derived from xm999n/aoko-client (see NOTICE.md).
#include "windows.h"
#include "winsock2.h"
#undef send
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <memory>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unordered_map>

namespace {
struct Event {
    std::mutex lock;
    std::condition_variable changed;
    bool signalled = false;

    void set(bool value) {
        std::lock_guard<std::mutex> guard(lock);
        signalled = value;
        if (value) changed.notify_all();
    }
};
using Handle = std::shared_ptr<Event>;
thread_local DWORD g_lastError = 0;
thread_local void* g_tlsSlots[128];
std::atomic<DWORD> g_tlsUsed{0};
}

HANDLE CreateEventW(void*, BOOL manual, BOOL initial, void*) {
    if (!manual) return nullptr;
    auto event = std::make_shared<Event>();
    event->signalled = initial;
    return new Handle(event);
}
BOOL SetEvent(HANDLE h) {
    if (!h) return FALSE;
    (*static_cast<Handle*>(h))->set(true);
    return TRUE;
}
BOOL ResetEvent(HANDLE h) {
    if (!h) return FALSE;
    (*static_cast<Handle*>(h))->set(false);
    return TRUE;
}

HANDLE CreateThread(void*, SIZE_T, LPTHREAD_START_ROUTINE start, void* arg, DWORD, DWORD*) {
    if (!start) return nullptr;
    try {
        auto event = std::make_shared<Event>();
        std::unique_ptr<Handle> handle(new Handle(event));
        std::thread([event, start, arg] {
            start(arg);
            event->set(true);
        }).detach();
        return handle.release();
    } catch (const std::exception&) {
        return nullptr;
    }
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms) {
    if (!h) return WAIT_FAILED;
    Handle event = *static_cast<Handle*>(h);
    std::unique_lock<std::mutex> guard(event->lock);
    auto ready = [&] { return event->signalled; };
    if (ms == INFINITE) event->changed.wait(guard, ready);
    else if (!event->changed.wait_for(guard, std::chrono::milliseconds(ms), ready))
        return WAIT_TIMEOUT;
    return WAIT_OBJECT_0;
}

BOOL CloseHandle(HANDLE h) {
    delete static_cast<Handle*>(h);
    return TRUE;
}

void GetLocalTime(SYSTEMTIME* out) {
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    tm value{};
    localtime_r(&now.tv_sec, &value);
    out->wHour = value.tm_hour;
    out->wMinute = value.tm_min;
    out->wSecond = value.tm_sec;
    out->wMilliseconds = now.tv_nsec / 1000000;
}
void CreateDirectoryA(const char* path, void*) { mkdir(path, 0700); }
void DeleteFileA(const char* path) { unlink(path); }
void MoveFileExA(const char* from, const char* to, int) { rename(from, to); }

DWORD GetModuleFileNameA(HMODULE, char* out, DWORD size) {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void*>(&GetModuleFileNameA), &info) ||
        !info.dli_fname || strlen(info.dli_fname) >= size) return 0;
    strcpy(out, info.dli_fname);
    return strlen(out);
}

namespace {
std::mutex g_moduleCacheMutex;
std::unordered_map<std::string, void*> g_moduleCache;

void* CachedDlopenNoLoad(const char* path) {
    std::lock_guard<std::mutex> guard(g_moduleCacheMutex);
    auto it = g_moduleCache.find(path);
    if (it != g_moduleCache.end()) return it->second;
    void* handle = dlopen(path, RTLD_LAZY | RTLD_NOLOAD);
    if (handle) g_moduleCache.emplace(path, handle);
    return handle;
}

void* FindLoadedModuleBySubstring(const char* needle) {
    FILE* maps = fopen("/proc/self/maps", "r");
    if (!maps) return nullptr;
    char line[1024];
    while (fgets(line, sizeof(line), maps)) {
        const char* slash = strchr(line, '/');
        if (!slash) continue;
        char path[PATH_MAX];
        size_t len = strlen(slash);
        while (len > 0 && (slash[len - 1] == '\n' || slash[len - 1] == '\r')) --len;
        if (len == 0 || len >= sizeof(path)) continue;
        memcpy(path, slash, len);
        path[len] = '\0';
        if (len > 10 && strcmp(path + len - 10, " (deleted)") == 0) continue;
        const char* base = strrchr(path, '/');
        base = base ? base + 1 : path;
        if (strstr(base, needle)) {
            void* handle = CachedDlopenNoLoad(path);
            if (handle) {
                fclose(maps);
                return handle;
            }
        }
    }
    fclose(maps);
    return nullptr;
}
} // namespace

HMODULE GetModuleHandleA(const char* name) {
    if (!name) return nullptr;
    if (!strcasecmp(name, "opengl32.dll")) {
        if (void* h = FindLoadedModuleBySubstring("libGL.so")) return h;
        return CachedDlopenNoLoad("libGL.so.1");
    }
    if (!strcasecmp(name, "vulkan-1.dll")) {
        if (void* h = FindLoadedModuleBySubstring("libvulkan.so")) return h;
        return CachedDlopenNoLoad("libvulkan.so.1");
    }
    if (!strcasecmp(name, "jvm.dll")) {
        return FindLoadedModuleBySubstring("libjvm.so");
    }
    if (!strcasecmp(name, "glfw.dll") || !strcasecmp(name, "glfw64.dll")) {
        return FindLoadedModuleBySubstring("libglfw");
    }
    if (!strcasecmp(name, "sdl3.dll")) {
        return FindLoadedModuleBySubstring("libSDL3");
    }
    return CachedDlopenNoLoad(name);
}
HMODULE LoadLibraryA(const char* name) {
    if (!name) return nullptr;
    if (void* loaded = GetModuleHandleA(name)) return loaded;
    if (!strcasecmp(name, "opengl32.dll")) return dlopen("libGL.so.1", RTLD_LAZY);
    if (!strcasecmp(name, "vulkan-1.dll")) return dlopen("libvulkan.so.1", RTLD_LAZY);
    return dlopen(name, RTLD_LAZY);
}
FARPROC GetProcAddress(HMODULE module, const char* name) {
    return module ? (FARPROC)dlsym(module, name) : nullptr;
}

void InitializeCriticalSection(CRITICAL_SECTION* cs) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&cs->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
}
void DeleteCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_destroy(&cs->mutex); }
void EnterCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_lock(&cs->mutex); }
void LeaveCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_unlock(&cs->mutex); }
BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs) { return !pthread_mutex_trylock(&cs->mutex); }
DWORD WINAPI GetTickCount(VOID) {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD)((uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull);
}

DWORD64 WINAPI GetTickCount64(VOID) {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD64)((uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull);
}

BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER* lpPerformanceCount) {
    if (!lpPerformanceCount) return FALSE;
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    lpPerformanceCount->QuadPart = (LONGLONG)((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
    return TRUE;
}

BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER* lpFrequency) {
    if (!lpFrequency) return FALSE;
    lpFrequency->QuadPart = 1000000000LL;
    return TRUE;
}

VOID WINAPI Sleep(DWORD dwMilliseconds) {
    if (dwMilliseconds == 0) { sched_yield(); return; }
    struct timespec req{};
    req.tv_sec = dwMilliseconds / 1000;
    req.tv_nsec = (long)(dwMilliseconds % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR) {}
}

BOOL WINAPI SwitchToThread(VOID) {
    sched_yield();
    return TRUE;
}

DWORD WINAPI GetCurrentThreadId(VOID) {
    return (DWORD)syscall(SYS_gettid);
}

DWORD WINAPI GetCurrentProcessId(VOID) {
    return (DWORD)getpid();
}

HANDLE WINAPI GetCurrentProcess(VOID) {
    return (HANDLE)(intptr_t)-1;
}

DWORD WINAPI GetLastError(VOID) { return g_lastError; }
VOID WINAPI SetLastError(DWORD dwErrCode) { g_lastError = dwErrCode; }

VOID WINAPI ExitThread(DWORD) {
    pthread_exit(nullptr);
}

VOID WINAPI FreeLibraryAndExitThread(HMODULE, DWORD dwExitCode) {
    // Never dlclose the bridge from inside its own JVM agent callbacks; stop the
    // worker thread instead. Detach() has already disabled the hooks and server.
    pthread_exit((void*)(uintptr_t)dwExitCode);
}

BOOL WINAPI DisableThreadLibraryCalls(HMODULE) { return TRUE; }

DWORD WINAPI TlsAlloc(VOID) {
    DWORD idx = g_tlsUsed.fetch_add(1, std::memory_order_acq_rel);
    return idx < 128 ? idx : TLS_OUT_OF_INDEXES;
}

BOOL WINAPI TlsFree(DWORD) { return TRUE; }

LPVOID WINAPI TlsGetValue(DWORD dwTlsIndex) {
    if (dwTlsIndex >= 128) { SetLastError(87); return nullptr; }
    return g_tlsSlots[dwTlsIndex];
}

BOOL WINAPI TlsSetValue(DWORD dwTlsIndex, LPVOID lpTlsValue) {
    if (dwTlsIndex >= 128) { SetLastError(87); return FALSE; }
    g_tlsSlots[dwTlsIndex] = lpTlsValue;
    return TRUE;
}

VOID WINAPI InitializeSRWLock(PSRWLOCK lock) {
    if (lock) pthread_rwlock_init(lock, nullptr);
}

VOID WINAPI AcquireSRWLockExclusive(PSRWLOCK lock) {
    if (lock) pthread_rwlock_wrlock(lock);
}

VOID WINAPI AcquireSRWLockShared(PSRWLOCK lock) {
    if (lock) pthread_rwlock_rdlock(lock);
}

VOID WINAPI ReleaseSRWLockExclusive(PSRWLOCK lock) {
    if (lock) pthread_rwlock_unlock(lock);
}

VOID WINAPI ReleaseSRWLockShared(PSRWLOCK lock) {
    if (lock) pthread_rwlock_unlock(lock);
}

BOOL WINAPI InitOnceExecuteOnce(PINIT_ONCE once, PINIT_ONCE_FN initFn, PVOID param, PVOID* context) {
    if (!once || !initFn) return FALSE;
    LONG state = __atomic_load_n(&once->state, __ATOMIC_ACQUIRE);
    if (state == 2) return TRUE;
    LONG expected = 0;
    if (__atomic_compare_exchange_n(&once->state, &expected, 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        BOOL result = initFn(once, param, context);
        __atomic_store_n(&once->state, 2, __ATOMIC_RELEASE);
        return result;
    }
    while (__atomic_load_n(&once->state, __ATOMIC_ACQUIRE) != 2) sched_yield();
    return TRUE;
}
DWORD WINAPI GetEnvironmentVariableA(LPCSTR lpName, LPSTR lpBuffer, DWORD nSize) {
    if (!lpName) return 0;
    const char* value = getenv(lpName);
    if (!value) return 0;
    DWORD len = (DWORD)strlen(value);
    if (!lpBuffer || nSize == 0) return len + 1;
    DWORD copy = len < nSize - 1 ? len : nSize - 1;
    memcpy(lpBuffer, value, copy);
    lpBuffer[copy] = '\0';
    return copy;
}

INT WINAPI lstrcmpiA(LPCSTR a, LPCSTR b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    return strcasecmp(a, b);
}

DWORD WINAPI GetDpiForWindow(HWND) { return 96; }
int WSAStartup(WORD, LPWSADATA lpWSAData) {
    if (lpWSAData) memset(lpWSAData, 0, sizeof(*lpWSAData));
    return 0;
}
int WSACleanup(void) { return 0; }
int WSAGetLastError(void) { return errno; }
void WSASetLastError(int iError) { errno = iError; }
int closesocket(SOCKET s) { return close(s) == 0 ? 0 : SOCKET_ERROR; }
int ioctlsocket(SOCKET s, long cmd, u_long* argp) {
    if (cmd == FIONBIO || cmd == (long)FIONBIO) {
        int value = argp ? (int)(*argp) : 0;
        return ioctl(s, FIONBIO, &value) == 0 ? 0 : SOCKET_ERROR;
    }
    if (cmd == FIONREAD) {
        int value = 0;
        int rc = ioctl(s, FIONREAD, &value);
        if (argp) *argp = (u_long)value;
        return rc == 0 ? 0 : SOCKET_ERROR;
    }
    return ioctl(s, cmd, argp) == 0 ? 0 : SOCKET_ERROR;
}
