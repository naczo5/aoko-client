// Native Linux frame, window and input observer (no Java agent / no ASM).
// Hooks GLFW/SDL3/GLX/EGL present and window-query entry points via our
// hde64-backed inline hook engine, and exposes the live in-process window
// snapshot through the Win32 surface consumed by bridge.cpp, bridge_261.cpp
// and render_backend.cpp.
#include "frame.h"
#include "MinHook.h"
#include "render_backend.h"

#include <EGL/egl.h>
#include <GL/gl.h>
#include <GL/glx.h>
#undef Bool
#undef Status
#undef None
#undef True
#undef False
#undef Success

#include <atomic>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <limits.h>
#include <mutex>
#include <string>
#include <unordered_map>

namespace {

constexpr int kGlfwFocused = 0x00020001;
constexpr int kGlfwCursor = 0x00033001;
constexpr int kGlfwCursorDisabled = 0x00034003;
constexpr uint64_t kSdlWindowInputFocus = 0x00000200ULL;
constexpr int kGlxWidth = 0x801D;
constexpr int kGlxHeight = 0x801E;
constexpr unsigned long kX11PointerRoot = 1;

struct FrameSnapshot {
    DWORD64 at = 0;
    int width = 0;
    int height = 0;
    POINT pointer{};
    bool valid = false;
    bool focused = false;
    bool captured = false;
    char windowClass[64] = {};
    char windowTitle[256] = {};
    jbyte keys[256] = {};
};

FrameSnapshot g_frame;
std::mutex g_lock;
std::atomic<bool> g_active{false};
std::atomic<bool> g_shuttingDown{false};
std::atomic<bool> g_glfwSawWindow{false};
std::atomic<bool> g_sdlSawWindow{false};
std::atomic<bool> g_x11SawWindow{false};
std::atomic<bool> g_glfwHooksInstalled{false};
std::atomic<bool> g_sdlHooksInstalled{false};
std::atomic<bool> g_glxHooksInstalled{false};
std::atomic<bool> g_eglHooksInstalled{false};
std::atomic<void*> g_glfwWindow{nullptr};
std::atomic<void*> g_sdlWindow{nullptr};
std::atomic<DWORD> g_windowThreadId{0};
std::atomic<DWORD64> g_lastSampleAt{0};
std::atomic<DWORD64> g_lastTitleAt{0};
std::atomic<bool (*)()> g_rightClickHandler{nullptr};
std::mutex g_libCacheMutex;
std::unordered_map<std::string, void*> g_libCache;

struct ScopedBoolFlag {
    bool& flag;
    bool active;
    explicit ScopedBoolFlag(bool& f) : flag(f), active(!f) {
        if (active) flag = true;
    }
    ~ScopedBoolFlag() {
        if (active) flag = false;
    }
};

thread_local bool t_inPresent = false;
thread_local bool t_sampling = false;

// --- GLFW function pointers ---
using GlfwSwapBuffersFn = void (*)(void*);
using GlfwWindowShouldCloseFn = int (*)(void*);
using GlfwGetFramebufferSizeFn = void (*)(void*, int*, int*);
using GlfwGetWindowSizeFn = void (*)(void*, int*, int*);
using GlfwGetWindowAttribFn = int (*)(void*, int);
using GlfwGetInputModeFn = int (*)(void*, int);
using GlfwGetCursorPosFn = void (*)(void*, double*, double*);
using GlfwGetMouseButtonFn = int (*)(void*, int);
using GlfwGetKeyFn = int (*)(void*, int);
using GlfwGetWindowTitleFn = const char* (*)(void*);

GlfwSwapBuffersFn o_glfwSwapBuffers = nullptr;
GlfwWindowShouldCloseFn o_glfwWindowShouldClose = nullptr;
GlfwGetFramebufferSizeFn o_glfwGetFramebufferSize = nullptr;
GlfwGetWindowSizeFn g_glfwGetWindowSize = nullptr;
GlfwGetFramebufferSizeFn g_glfwGetFramebufferSize = nullptr;
GlfwGetWindowAttribFn g_glfwGetWindowAttrib = nullptr;
GlfwGetInputModeFn g_glfwGetInputMode = nullptr;
GlfwGetCursorPosFn g_glfwGetCursorPos = nullptr;
GlfwGetMouseButtonFn g_glfwGetMouseButton = nullptr;
GlfwGetKeyFn g_glfwGetKey = nullptr;
GlfwGetWindowTitleFn g_glfwGetWindowTitle = nullptr;
void* g_glfwLib = nullptr;

// --- SDL3 function pointers ---
using SdlSwapWindowFn = bool (*)(void*);
using SdlGetWindowFlagsFn = uint64_t (*)(void*);
using SdlGetWindowSizeFn = bool (*)(void*, int*, int*);
using SdlGetWindowRelativeMouseModeFn = bool (*)(void*);
using SdlGetMouseStateFn = uint32_t (*)(float*, float*);
using SdlGetKeyboardStateFn = const bool* (*)(int*);
using SdlGetWindowTitleFn = const char* (*)(void*);

SdlSwapWindowFn o_sdlSwapWindow = nullptr;
SdlGetWindowFlagsFn o_sdlGetWindowFlags = nullptr;
SdlGetWindowFlagsFn g_sdlGetWindowFlags = nullptr;
SdlGetWindowSizeFn g_sdlGetWindowSize = nullptr;
SdlGetWindowSizeFn g_sdlGetWindowSizeInPixels = nullptr;
SdlGetWindowRelativeMouseModeFn g_sdlGetRelativeMouse = nullptr;
SdlGetMouseStateFn g_sdlGetMouseState = nullptr;
SdlGetKeyboardStateFn g_sdlGetKeyboardState = nullptr;
SdlGetWindowTitleFn g_sdlGetWindowTitle = nullptr;
void* g_sdlLib = nullptr;

// --- GLX / EGL / X11 function pointers ---
using GlxSwapBuffersFn = void (*)(void*, unsigned long);
using GlxQueryDrawableFn = void (*)(void*, unsigned long, int, unsigned int*);
using EglSwapBuffersFn = EGLBoolean (*)(EGLDisplay, EGLSurface);
using XGetInputFocusFn = int (*)(void*, unsigned long*, int*);
using XQueryTreeFn = int (*)(void*, unsigned long, unsigned long*, unsigned long*,
                             unsigned long**, unsigned int*);
using XFreeFn = int (*)(void*);
using XQueryPointerFn = int (*)(void*, unsigned long, unsigned long*, unsigned long*,
                                int*, int*, int*, int*, unsigned int*);
using XQueryKeymapFn = int (*)(void*, char[32]);
using XkbKeycodeToKeysymFn = unsigned long (*)(void*, unsigned char, int, int);
using XFetchNameFn = int (*)(void*, unsigned long, char**);

GlxSwapBuffersFn o_glxSwapBuffers = nullptr;
GlxQueryDrawableFn g_glxQueryDrawable = nullptr;
EglSwapBuffersFn o_eglSwapBuffers = nullptr;
XGetInputFocusFn g_xGetInputFocus = nullptr;
XQueryTreeFn g_xQueryTree = nullptr;
XFreeFn g_xFree = nullptr;
XQueryPointerFn g_xQueryPointer = nullptr;
XQueryKeymapFn g_xQueryKeymap = nullptr;
XkbKeycodeToKeysymFn g_xkbKeycodeToKeysym = nullptr;
XFetchNameFn g_xFetchName = nullptr;
bool g_x11Loaded = false;

bool FocusedLocked() {
    return g_frame.valid && g_frame.focused &&
           (GetTickCount64() - g_frame.at) < 250;
}

void CopyString(char* dst, size_t dstCap, const char* src) {
    if (!dst || dstCap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dstCap) len = dstCap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

bool EndsWith(const char* s, const char* suffix) {
    size_t sl = strlen(s);
    size_t xl = strlen(suffix);
    return sl >= xl && strcmp(s + sl - xl, suffix) == 0;
}

void* FindMappedLibrary(const char* needle, bool exactPrefix) {
    FILE* maps = fopen("/proc/self/maps", "r");
    if (!maps) return nullptr;
    char line[1024];
    size_t nlen = strlen(needle);
    while (fgets(line, sizeof(line), maps)) {
        const char* slash = strchr(line, '/');
        if (!slash) continue;
        char path[PATH_MAX];
        size_t len = strlen(slash);
        while (len > 0 && (slash[len - 1] == '\n' || slash[len - 1] == '\r')) --len;
        if (len == 0 || len >= sizeof(path)) continue;
        memcpy(path, slash, len);
        path[len] = '\0';
        if (EndsWith(path, " (deleted)")) continue;
        const char* base = strrchr(path, '/');
        base = base ? base + 1 : path;
        bool match = exactPrefix
            ? (strncmp(base, needle, nlen) == 0 && (base[nlen] == '.' || base[nlen] == '-' || base[nlen] == '\0'))
            : (strstr(base, needle) != nullptr);
        if (!match) continue;
        {
            std::lock_guard<std::mutex> guard(g_libCacheMutex);
            auto it = g_libCache.find(path);
            if (it != g_libCache.end()) {
                fclose(maps);
                return it->second;
            }
            void* handle = dlopen(path, RTLD_LAZY | RTLD_NOLOAD);
            if (handle) {
                g_libCache.emplace(path, handle);
                fclose(maps);
                return handle;
            }
        }
    }
    fclose(maps);
    return nullptr;
}

bool HookSymbol(void* target, void* detour, void** original, LinuxLogFn log, const char* label) {
    if (!target || !detour) return false;
    MH_STATUS cs = MH_CreateHook(target, detour, original);
    if (cs == MH_ERROR_ALREADY_CREATED) return true;
    if (cs != MH_OK) {
        if (log) {
            std::string msg = std::string("Linux hook create failed for ") + label +
                              " status=" + std::to_string(static_cast<int>(cs));
            log(msg.c_str());
        }
        return false;
    }
    MH_STATUS es = MH_EnableHook(target);
    if (es != MH_OK) {
        if (log) {
            std::string msg = std::string("Linux hook enable failed for ") + label +
                              " status=" + std::to_string(static_cast<int>(es));
            log(msg.c_str());
        }
        return false;
    }
    if (log) {
        std::string msg = std::string("Linux hook installed: ") + label;
        log(msg.c_str());
    }
    return true;
}

void SampleGlfw(void* window, bool force = false) {
    if (!window || t_sampling || !g_glfwGetWindowAttrib) return;
    const DWORD64 now = GetTickCount64();
    if (!force && (now - g_lastSampleAt.load(std::memory_order_relaxed)) < 4) return;
    ScopedBoolFlag guardFlag(t_sampling);
    g_windowThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    g_glfwWindow.store(window, std::memory_order_release);
    g_glfwSawWindow.store(true, std::memory_order_release);

    const bool active = g_glfwGetWindowAttrib(window, kGlfwFocused) != 0;
    const bool grabbed = g_glfwGetInputMode
        ? (g_glfwGetInputMode(window, kGlfwCursor) == kGlfwCursorDisabled)
        : false;
    int winW = 0, winH = 0, fbW = 0, fbH = 0;
    if (g_glfwGetWindowSize) g_glfwGetWindowSize(window, &winW, &winH);
    if (o_glfwGetFramebufferSize) o_glfwGetFramebufferSize(window, &fbW, &fbH);
    else if (g_glfwGetFramebufferSize) g_glfwGetFramebufferSize(window, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) { fbW = winW; fbH = winH; }
    if (winW <= 0 || winH <= 0) { winW = fbW; winH = fbH; }

    double cx = 0.0, cy = 0.0;
    if (g_glfwGetCursorPos) g_glfwGetCursorPos(window, &cx, &cy);

    jbyte keys[256] = {};
    if (g_glfwGetMouseButton) {
        keys[1] = g_glfwGetMouseButton(window, 0) ? 1 : 0;
        keys[2] = g_glfwGetMouseButton(window, 1) ? 1 : 0;
        keys[4] = g_glfwGetMouseButton(window, 2) ? 1 : 0;
    }
    if (g_glfwGetKey) {
        for (int code = 'A'; code <= 'Z'; ++code) keys[code] = g_glfwGetKey(window, code) ? 1 : 0;
        for (int code = '0'; code <= '9'; ++code) keys[code] = g_glfwGetKey(window, code) ? 1 : 0;
        keys[32] = g_glfwGetKey(window, 32) ? 1 : 0;   // Space
        keys[13] = g_glfwGetKey(window, 257) ? 1 : 0;  // Enter
        keys[27] = g_glfwGetKey(window, 256) ? 1 : 0;  // Escape
        keys[9]  = g_glfwGetKey(window, 258) ? 1 : 0;  // Tab
        keys[8]  = g_glfwGetKey(window, 259) ? 1 : 0;  // Backspace
        for (int i = 0; i < 3; ++i) {
            keys[160 + i * 2] = g_glfwGetKey(window, 340 + i) ? 1 : 0;
            keys[161 + i * 2] = g_glfwGetKey(window, 344 + i) ? 1 : 0;
            keys[16 + i] = keys[160 + i * 2] | keys[161 + i * 2];
        }
        keys[37] = g_glfwGetKey(window, 263) ? 1 : 0; // Left
        keys[38] = g_glfwGetKey(window, 265) ? 1 : 0; // Up
        keys[39] = g_glfwGetKey(window, 262) ? 1 : 0; // Right
        keys[40] = g_glfwGetKey(window, 264) ? 1 : 0; // Down
        for (int i = 0; i < 12; ++i) keys[112 + i] = g_glfwGetKey(window, 290 + i) ? 1 : 0; // F1..F12
    }
    const char* title = nullptr;
    const DWORD64 lastTitle = g_lastTitleAt.load(std::memory_order_relaxed);
    if (g_glfwGetWindowTitle && ((force && lastTitle == 0) || (now - lastTitle) >= 1000)) {
        g_lastTitleAt.store(now, std::memory_order_relaxed);
        title = g_glfwGetWindowTitle(window);
    }

    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_frame.valid = fbW > 0 && fbH > 0;
        g_frame.width = fbW;
        g_frame.height = fbH;
        g_frame.pointer.x = static_cast<LONG>(cx * fbW / (winW > 0 ? winW : 1));
        g_frame.pointer.y = static_cast<LONG>(cy * fbH / (winH > 0 ? winH : 1));
        g_frame.focused = active && g_frame.valid;
        g_frame.captured = grabbed;
        memcpy(g_frame.keys, keys, sizeof(keys));
        CopyString(g_frame.windowClass, sizeof(g_frame.windowClass), "GLFW30");
        if (title) CopyString(g_frame.windowTitle, sizeof(g_frame.windowTitle), title);
        g_frame.at = now;
    }
    g_lastSampleAt.store(now, std::memory_order_relaxed);
}

void SampleSdl(void* window, bool force = false) {
    if (!window || t_sampling) return;
    const DWORD64 now = GetTickCount64();
    if (!force && (now - g_lastSampleAt.load(std::memory_order_relaxed)) < 4) return;
    ScopedBoolFlag guardFlag(t_sampling);
    g_windowThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    g_sdlWindow.store(window, std::memory_order_release);
    g_sdlSawWindow.store(true, std::memory_order_release);

    const uint64_t flags = o_sdlGetWindowFlags
        ? o_sdlGetWindowFlags(window)
        : (g_sdlGetWindowFlags ? g_sdlGetWindowFlags(window) : 0);
    const bool active = (flags & kSdlWindowInputFocus) != 0;
    const bool grabbed = g_sdlGetRelativeMouse ? g_sdlGetRelativeMouse(window) : false;

    int winW = 0, winH = 0, fbW = 0, fbH = 0;
    if (g_sdlGetWindowSize) g_sdlGetWindowSize(window, &winW, &winH);
    if (g_sdlGetWindowSizeInPixels) g_sdlGetWindowSizeInPixels(window, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) { fbW = winW; fbH = winH; }
    if (winW <= 0 || winH <= 0) { winW = fbW; winH = fbH; }

    float mx = 0.0f, my = 0.0f;
    jbyte keys[256] = {};
    if (g_sdlGetMouseState) {
        const uint32_t buttons = g_sdlGetMouseState(&mx, &my);
        keys[1] = (buttons & 1u) ? 1 : 0;
        keys[4] = (buttons & 2u) ? 1 : 0;
        keys[2] = (buttons & 4u) ? 1 : 0;
    }
    if (g_sdlGetKeyboardState) {
        int count = 0;
        const bool* down = g_sdlGetKeyboardState(&count);
        if (down && count >= 232) {
            for (int i = 0; i < 26; ++i) keys['A' + i] = down[4 + i] ? 1 : 0;
            for (int i = 0; i < 9; ++i) keys['1' + i] = down[30 + i] ? 1 : 0;
            keys['0'] = down[39] ? 1 : 0;
            keys[13] = down[40] ? 1 : 0;
            keys[27] = down[41] ? 1 : 0;
            keys[8]  = down[42] ? 1 : 0;
            keys[9]  = down[43] ? 1 : 0;
            keys[32] = down[44] ? 1 : 0;
            for (int i = 0; i < 12; ++i) keys[112 + i] = down[58 + i] ? 1 : 0;
            keys[39] = down[79] ? 1 : 0;
            keys[37] = down[80] ? 1 : 0;
            keys[40] = down[81] ? 1 : 0;
            keys[38] = down[82] ? 1 : 0;
            keys[160] = down[225] ? 1 : 0; keys[161] = down[229] ? 1 : 0;
            keys[162] = down[224] ? 1 : 0; keys[163] = down[228] ? 1 : 0;
            keys[164] = down[226] ? 1 : 0; keys[165] = down[230] ? 1 : 0;
            keys[16] = keys[160] | keys[161];
            keys[17] = keys[162] | keys[163];
            keys[18] = keys[164] | keys[165];
        }
    }
    const char* title = nullptr;
    const DWORD64 lastTitle = g_lastTitleAt.load(std::memory_order_relaxed);
    if (g_sdlGetWindowTitle && ((force && lastTitle == 0) || (now - lastTitle) >= 1000)) {
        g_lastTitleAt.store(now, std::memory_order_relaxed);
        title = g_sdlGetWindowTitle(window);
    }

    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_frame.valid = fbW > 0 && fbH > 0;
        g_frame.width = fbW;
        g_frame.height = fbH;
        g_frame.pointer.x = static_cast<LONG>(mx * fbW / (winW > 0 ? winW : 1));
        g_frame.pointer.y = static_cast<LONG>(my * fbH / (winH > 0 ? winH : 1));
        g_frame.focused = active && g_frame.valid;
        g_frame.captured = grabbed;
        memcpy(g_frame.keys, keys, sizeof(keys));
        CopyString(g_frame.windowClass, sizeof(g_frame.windowClass), "SDL_app");
        if (title) CopyString(g_frame.windowTitle, sizeof(g_frame.windowTitle), title);
        g_frame.at = now;
    }
    g_lastSampleAt.store(now, std::memory_order_relaxed);
}

void EnsureX11Loaded() {
    if (g_x11Loaded) return;
    g_x11Loaded = true;
    void* x11 = FindMappedLibrary("libX11.so", true);
    if (!x11) return;
    g_xGetInputFocus = reinterpret_cast<XGetInputFocusFn>(dlsym(x11, "XGetInputFocus"));
    g_xQueryTree = reinterpret_cast<XQueryTreeFn>(dlsym(x11, "XQueryTree"));
    g_xFree = reinterpret_cast<XFreeFn>(dlsym(x11, "XFree"));
    g_xQueryPointer = reinterpret_cast<XQueryPointerFn>(dlsym(x11, "XQueryPointer"));
    g_xQueryKeymap = reinterpret_cast<XQueryKeymapFn>(dlsym(x11, "XQueryKeymap"));
    g_xkbKeycodeToKeysym = reinterpret_cast<XkbKeycodeToKeysymFn>(dlsym(x11, "XkbKeycodeToKeysym"));
    g_xFetchName = reinterpret_cast<XFetchNameFn>(dlsym(x11, "XFetchName"));
}

int KeysymToVk(unsigned long sym) {
    if (sym >= 'a' && sym <= 'z') return static_cast<int>(sym - 'a' + 'A');
    if (sym >= 'A' && sym <= 'Z') return static_cast<int>(sym);
    if (sym >= '0' && sym <= '9') return static_cast<int>(sym);
    if (sym >= 0xFFBE && sym <= 0xFFC9) return 112 + static_cast<int>(sym - 0xFFBE); // F1..F12
    switch (sym) {
        case 0x0020: return 32;  // Space
        case 0xFF0D: return 13;  // Return
        case 0xFF1B: return 27;  // Escape
        case 0xFF09: return 9;   // Tab
        case 0xFF08: return 8;   // Backspace
        case 0xFFE1: return 160; // Shift_L
        case 0xFFE2: return 161; // Shift_R
        case 0xFFE3: return 162; // Control_L
        case 0xFFE4: return 163; // Control_R
        case 0xFFE9: return 164; // Alt_L
        case 0xFFEA: return 165; // Alt_R
        case 0xFF51: return 37;  // Left
        case 0xFF52: return 38;  // Up
        case 0xFF53: return 39;  // Right
        case 0xFF54: return 40;  // Down
        default: return 0;
    }
}

bool X11FocusMatchesDrawable(void* dpy, unsigned long focus, unsigned long drawable) {
    if (focus == 0 || focus == kX11PointerRoot || !drawable) return false;
    if (focus == drawable) return true;
    if (!g_xQueryTree || !g_xFree) return false;
    unsigned long cur = focus;
    for (int depth = 0; depth < 8 && cur != 0; ++depth) {
        unsigned long root = 0, parent = 0, *children = nullptr;
        unsigned int nchildren = 0;
        if (!g_xQueryTree(dpy, cur, &root, &parent, &children, &nchildren)) break;
        if (children) g_xFree(children);
        if (parent == drawable) return true;
        if (parent == root || parent == cur) break;
        cur = parent;
    }
    return false;
}

void SampleX11(void* dpy, unsigned long drawable) {
    if (t_sampling) return;
    ScopedBoolFlag guardFlag(t_sampling);
    g_windowThreadId.store(GetCurrentThreadId(), std::memory_order_release);
    EnsureX11Loaded();
    g_x11SawWindow.store(true, std::memory_order_release);

    unsigned int uw = 0, uh = 0;
    if (g_glxQueryDrawable && dpy && drawable) {
        g_glxQueryDrawable(dpy, drawable, kGlxWidth, &uw);
        g_glxQueryDrawable(dpy, drawable, kGlxHeight, &uh);
    }
    if (uw == 0 || uh == 0) {
        GLint vp[4] = {};
        glGetIntegerv(GL_VIEWPORT, vp);
        if (vp[2] > 0 && vp[3] > 0) {
            uw = static_cast<unsigned int>(vp[2]);
            uh = static_cast<unsigned int>(vp[3]);
        }
    }

    unsigned long activeWindow = 0;
    bool active = false;
    if (dpy && g_xGetInputFocus) {
        unsigned long focus = 0;
        int revert = 0;
        g_xGetInputFocus(dpy, &focus, &revert);
        if (X11FocusMatchesDrawable(dpy, focus, drawable)) {
            activeWindow = focus;
            active = true;
        }
    }
    int wx = 0, wy = 0;
    jbyte keys[256] = {};
    char titleBuf[256] = {};
    const DWORD64 now = GetTickCount64();
    // Only query X11 pointer, keymap and title when focus is confirmed to be our own window.
    // Querying foreign windows leaks their titles and can trigger BadWindow under LWJGL 2.
    if (active && dpy && activeWindow) {
        if (g_xQueryPointer) {
            unsigned long root = 0, child = 0;
            int rx = 0, ry = 0;
            unsigned int mask = 0;
            if (g_xQueryPointer(dpy, activeWindow, &root, &child, &rx, &ry, &wx, &wy, &mask)) {
                keys[1] = (mask & (1u << 8)) ? 1 : 0;  // Button1Mask
                keys[4] = (mask & (1u << 9)) ? 1 : 0;  // Button2Mask
                keys[2] = (mask & (1u << 10)) ? 1 : 0; // Button3Mask
            }
        }
        if (g_xQueryKeymap && g_xkbKeycodeToKeysym) {
            char map[32] = {};
            g_xQueryKeymap(dpy, map);
            for (int kc = 8; kc < 256; ++kc) {
                if ((map[kc >> 3] & (1 << (kc & 7))) == 0) continue;
                unsigned long sym = g_xkbKeycodeToKeysym(dpy, static_cast<unsigned char>(kc), 0, 0);
                int vk = KeysymToVk(sym);
                if (vk > 0 && vk < 256) keys[vk] = 1;
            }
            keys[16] = keys[160] | keys[161];
            keys[17] = keys[162] | keys[163];
            keys[18] = keys[164] | keys[165];
        }
        const DWORD64 lastTitle = g_lastTitleAt.load(std::memory_order_relaxed);
        if (g_xFetchName && g_xFree && (lastTitle == 0 || (now - lastTitle) >= 1000)) {
            g_lastTitleAt.store(now, std::memory_order_relaxed);
            char* raw = nullptr;
            if (g_xFetchName(dpy, activeWindow, &raw) && raw) {
                CopyString(titleBuf, sizeof(titleBuf), raw);
                g_xFree(raw);
            }
        }
    }

    std::lock_guard<std::mutex> guard(g_lock);
    g_frame.valid = uw > 0 && uh > 0;
    g_frame.width = static_cast<int>(uw);
    g_frame.height = static_cast<int>(uh);
    g_frame.pointer.x = wx;
    g_frame.pointer.y = wy;
    g_frame.focused = active && g_frame.valid;
    g_frame.captured = false;
    memcpy(g_frame.keys, keys, sizeof(keys));
    CopyString(g_frame.windowClass, sizeof(g_frame.windowClass), "LWJGL");
    if (titleBuf[0]) CopyString(g_frame.windowTitle, sizeof(g_frame.windowTitle), titleBuf);
    g_frame.at = now;
}

void Hooked_glfwSwapBuffers(void* window) {
    SampleGlfw(window, true);
    if (!t_inPresent && g_active.load(std::memory_order_acquire) && wglGetCurrentContext()) {
        ScopedBoolFlag presentFlag(t_inPresent);
        RenderLinuxFrame(&g_frame);
    }
    if (o_glfwSwapBuffers) o_glfwSwapBuffers(window);
}

int Hooked_glfwWindowShouldClose(void* window) {
    if (window && !t_inPresent) SampleGlfw(window, false);
    return o_glfwWindowShouldClose ? o_glfwWindowShouldClose(window) : 0;
}

void Hooked_glfwGetFramebufferSize(void* window, int* w, int* h) {
    if (o_glfwGetFramebufferSize) o_glfwGetFramebufferSize(window, w, h);
    if (window && !t_sampling) SampleGlfw(window, false);
}

bool Hooked_sdlSwapWindow(void* window) {
    SampleSdl(window, true);
    if (!t_inPresent && g_active.load(std::memory_order_acquire) && wglGetCurrentContext()) {
        ScopedBoolFlag presentFlag(t_inPresent);
        RenderLinuxFrame(&g_frame);
    }
    return o_sdlSwapWindow ? o_sdlSwapWindow(window) : false;
}

uint64_t Hooked_sdlGetWindowFlags(void* window) {
    uint64_t flags = o_sdlGetWindowFlags ? o_sdlGetWindowFlags(window) : 0;
    if (window && !t_sampling) SampleSdl(window, false);
    return flags;
}

void Hooked_glxSwapBuffers(void* dpy, unsigned long drawable) {
    if (!t_inPresent && !g_glfwSawWindow.load(std::memory_order_acquire) &&
        !g_sdlSawWindow.load(std::memory_order_acquire)) {
        SampleX11(dpy, drawable);
        if (g_active.load(std::memory_order_acquire) && wglGetCurrentContext()) {
            ScopedBoolFlag presentFlag(t_inPresent);
            RenderLinuxFrame(&g_frame);
        }
    }
    if (o_glxSwapBuffers) o_glxSwapBuffers(dpy, drawable);
}

EGLBoolean Hooked_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
    if (!t_inPresent && !g_glfwSawWindow.load(std::memory_order_acquire) &&
        !g_sdlSawWindow.load(std::memory_order_acquire)) {
        EGLint w = 0, h = 0;
        eglQuerySurface(dpy, surface, EGL_WIDTH, &w);
        eglQuerySurface(dpy, surface, EGL_HEIGHT, &h);
        if (w > 0 && h > 0) {
            g_windowThreadId.store(GetCurrentThreadId(), std::memory_order_release);
            std::lock_guard<std::mutex> guard(g_lock);
            g_frame.valid = true;
            g_frame.width = w;
            g_frame.height = h;
            CopyString(g_frame.windowClass, sizeof(g_frame.windowClass), "LWJGL");
            g_frame.at = GetTickCount64();
        }
        if (g_active.load(std::memory_order_acquire) && wglGetCurrentContext()) {
            ScopedBoolFlag presentFlag(t_inPresent);
            RenderLinuxFrame(&g_frame);
        }
    }
    return o_eglSwapBuffers ? o_eglSwapBuffers(dpy, surface) : EGL_FALSE;
}

void TryInstallGlfwHooks(LinuxLogFn log) {
    if (g_glfwHooksInstalled.load()) return;
    void* lib = FindMappedLibrary("libglfw", true);
    if (!lib) return;
    g_glfwLib = lib;
    g_glfwGetWindowSize = reinterpret_cast<GlfwGetWindowSizeFn>(dlsym(lib, "glfwGetWindowSize"));
    g_glfwGetFramebufferSize = reinterpret_cast<GlfwGetFramebufferSizeFn>(dlsym(lib, "glfwGetFramebufferSize"));
    g_glfwGetWindowAttrib = reinterpret_cast<GlfwGetWindowAttribFn>(dlsym(lib, "glfwGetWindowAttrib"));
    g_glfwGetInputMode = reinterpret_cast<GlfwGetInputModeFn>(dlsym(lib, "glfwGetInputMode"));
    g_glfwGetCursorPos = reinterpret_cast<GlfwGetCursorPosFn>(dlsym(lib, "glfwGetCursorPos"));
    g_glfwGetMouseButton = reinterpret_cast<GlfwGetMouseButtonFn>(dlsym(lib, "glfwGetMouseButton"));
    g_glfwGetKey = reinterpret_cast<GlfwGetKeyFn>(dlsym(lib, "glfwGetKey"));
    g_glfwGetWindowTitle = reinterpret_cast<GlfwGetWindowTitleFn>(dlsym(lib, "glfwGetWindowTitle"));

    bool ok = false;
    ok |= HookSymbol(dlsym(lib, "glfwSwapBuffers"),
                     reinterpret_cast<void*>(Hooked_glfwSwapBuffers),
                     reinterpret_cast<void**>(&o_glfwSwapBuffers), log, "glfwSwapBuffers");
    ok |= HookSymbol(dlsym(lib, "glfwWindowShouldClose"),
                     reinterpret_cast<void*>(Hooked_glfwWindowShouldClose),
                     reinterpret_cast<void**>(&o_glfwWindowShouldClose), log, "glfwWindowShouldClose");
    ok |= HookSymbol(reinterpret_cast<void*>(g_glfwGetFramebufferSize),
                     reinterpret_cast<void*>(Hooked_glfwGetFramebufferSize),
                     reinterpret_cast<void**>(&o_glfwGetFramebufferSize), log, "glfwGetFramebufferSize");
    if (ok) g_glfwHooksInstalled.store(true);
}

void TryInstallSdlHooks(LinuxLogFn log) {
    if (g_sdlHooksInstalled.load()) return;
    void* lib = FindMappedLibrary("libSDL3", true);
    if (!lib) return;
    g_sdlLib = lib;
    g_sdlGetWindowFlags = reinterpret_cast<SdlGetWindowFlagsFn>(dlsym(lib, "SDL_GetWindowFlags"));
    g_sdlGetWindowSize = reinterpret_cast<SdlGetWindowSizeFn>(dlsym(lib, "SDL_GetWindowSize"));
    g_sdlGetWindowSizeInPixels = reinterpret_cast<SdlGetWindowSizeFn>(dlsym(lib, "SDL_GetWindowSizeInPixels"));
    g_sdlGetRelativeMouse = reinterpret_cast<SdlGetWindowRelativeMouseModeFn>(dlsym(lib, "SDL_GetWindowRelativeMouseMode"));
    g_sdlGetMouseState = reinterpret_cast<SdlGetMouseStateFn>(dlsym(lib, "SDL_GetMouseState"));
    g_sdlGetKeyboardState = reinterpret_cast<SdlGetKeyboardStateFn>(dlsym(lib, "SDL_GetKeyboardState"));
    g_sdlGetWindowTitle = reinterpret_cast<SdlGetWindowTitleFn>(dlsym(lib, "SDL_GetWindowTitle"));

    bool ok = false;
    ok |= HookSymbol(dlsym(lib, "SDL_GL_SwapWindow"),
                     reinterpret_cast<void*>(Hooked_sdlSwapWindow),
                     reinterpret_cast<void**>(&o_sdlSwapWindow), log, "SDL_GL_SwapWindow");
    ok |= HookSymbol(reinterpret_cast<void*>(g_sdlGetWindowFlags),
                     reinterpret_cast<void*>(Hooked_sdlGetWindowFlags),
                     reinterpret_cast<void**>(&o_sdlGetWindowFlags), log, "SDL_GetWindowFlags");
    if (ok) g_sdlHooksInstalled.store(true);
}

void TryInstallGlxHooks(LinuxLogFn log) {
    if (g_glxHooksInstalled.load()) return;
    void* lib = FindMappedLibrary("libGLX.so", true);
    if (!lib) lib = FindMappedLibrary("libGL.so", true);
    if (!lib) return;
    g_glxQueryDrawable = reinterpret_cast<GlxQueryDrawableFn>(dlsym(lib, "glXQueryDrawable"));
    void* sym = dlsym(lib, "glXSwapBuffers");
    if (HookSymbol(sym, reinterpret_cast<void*>(Hooked_glxSwapBuffers),
                   reinterpret_cast<void**>(&o_glxSwapBuffers), log, "glXSwapBuffers")) {
        g_glxHooksInstalled.store(true);
    }
}

void TryInstallEglHooks(LinuxLogFn log) {
    if (g_eglHooksInstalled.load()) return;
    void* lib = FindMappedLibrary("libEGL.so", true);
    if (!lib) return;
    void* sym = dlsym(lib, "eglSwapBuffers");
    if (HookSymbol(sym, reinterpret_cast<void*>(Hooked_eglSwapBuffers),
                   reinterpret_cast<void**>(&o_eglSwapBuffers), log, "eglSwapBuffers")) {
        g_eglHooksInstalled.store(true);
    }
}

void* AokoLinuxBootstrapThread(void*) {
    StartLinuxBridge(nullptr);
    return nullptr;
}

__attribute__((constructor)) static void AokoLinuxOnLoad() {
    // Minimal constructor under glibc's _dl_load_lock: defer log I/O, JVM
    // lookup and hook installation until a detached pthread runs outside dlopen.
    pthread_t tid;
    if (pthread_create(&tid, nullptr, AokoLinuxBootstrapThread, nullptr) == 0) {
        pthread_detach(tid);
    }
}

} // namespace

void* LinuxFindLoadedLibrary(const char* baseNameNeedle) {
    return baseNameNeedle ? FindMappedLibrary(baseNameNeedle, false) : nullptr;
}

void* LinuxGetGlfwSymbol(const char* name) {
    if (!name) return nullptr;
    void* lib = g_glfwLib ? g_glfwLib : FindMappedLibrary("libglfw", true);
    return lib ? dlsym(lib, name) : nullptr;
}

bool LinuxIsSdlBackend() {
    return g_sdlSawWindow.load(std::memory_order_acquire) ||
           (!g_glfwLib && FindMappedLibrary("libSDL3", true) != nullptr);
}

void LinuxSetRightClickHandler(bool (*handler)()) {
    g_rightClickHandler.store(handler, std::memory_order_release);
}

void LinuxNoteBridgeDir(const char*) {}

JavaVM* FindLinuxJvm(LinuxLogFn log) {
    using GetCreatedVMsFn = jint(JNICALL*)(JavaVM**, jsize, jsize*);
    GetCreatedVMsFn fn = reinterpret_cast<GetCreatedVMsFn>(dlsym(RTLD_DEFAULT, "JNI_GetCreatedJavaVMs"));
    if (!fn) {
        for (int attempt = 0; attempt < 10 && !fn; ++attempt) {
            if (void* jvmLib = FindMappedLibrary("libjvm.so", false)) {
                fn = reinterpret_cast<GetCreatedVMsFn>(dlsym(jvmLib, "JNI_GetCreatedJavaVMs"));
            }
            if (!fn) Sleep(500);
        }
    }
    if (!fn) {
        if (log) log("ERROR: JNI_GetCreatedJavaVMs not found in target JVM.");
        return nullptr;
    }
    JavaVM* vm = nullptr;
    jsize count = 0;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (fn(&vm, 1, &count) == JNI_OK && vm && count > 0) return vm;
        Sleep(500);
    }
    if (log) log("ERROR: No active JavaVM returned by JNI_GetCreatedJavaVMs.");
    return nullptr;
}

bool InstallLinuxFrameHooks(LinuxLogFn log) {
    if (g_shuttingDown.load(std::memory_order_acquire)) return false;
    MH_STATUS initStatus = MH_Initialize();
    if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
        if (log) log("ERROR: Linux inline hook init failed.");
        return false;
    }
    TryInstallGlfwHooks(log);
    TryInstallSdlHooks(log);
    TryInstallGlxHooks(log);
    TryInstallEglHooks(log);
    if (!g_shuttingDown.load(std::memory_order_acquire)) {
        g_active.store(true, std::memory_order_release);
    }
    return g_glfwHooksInstalled.load() || g_sdlHooksInstalled.load() ||
           g_glxHooksInstalled.load() || g_eglHooksInstalled.load();
}

void ShutdownLinuxFrameHooks() {
    g_shuttingDown.store(true, std::memory_order_release);
    g_active.store(false, std::memory_order_release);
}

void WriteLinuxWindow(lc::transport::JsonObjectWriter& out) {
    std::lock_guard<std::mutex> guard(g_lock);
    const bool focused = FocusedLocked();
    out.Int("windowPid", GetCurrentProcessId());
    out.Bool("windowFocused", focused);
    out.Bool("cursorCaptured", focused && g_frame.captured);
}

void RenderBackend_Shutdown(); // provided by render_backend.cpp

HWND GetForegroundWindow() {
    std::lock_guard<std::mutex> guard(g_lock);
    return FocusedLocked() ? &g_frame : nullptr;
}
BOOL IsWindow(HWND w) {
    std::lock_guard<std::mutex> guard(g_lock);
    return w == &g_frame && g_active.load(std::memory_order_acquire) && g_frame.valid;
}
BOOL IsWindowVisible(HWND w) { return IsWindow(w); }
BOOL EnumWindows(WNDENUMPROC proc, LPARAM lp) {
    if (!proc) return FALSE;
    bool ready = false;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        ready = g_active.load(std::memory_order_acquire) && g_frame.valid;
    }
    if (ready) proc(&g_frame, lp);
    return TRUE;
}
HWND GetWindow(HWND, UINT) { return nullptr; }
INT GetWindowTextA(HWND w, LPSTR out, INT cap) {
    if (!out || cap <= 0) return 0;
    std::lock_guard<std::mutex> guard(g_lock);
    if (w != &g_frame || !g_frame.valid) {
        out[0] = '\0';
        return 0;
    }
    CopyString(out, static_cast<size_t>(cap), g_frame.windowTitle);
    return static_cast<INT>(strlen(out));
}
BOOL GetClientRect(HWND w, RECT* bounds) {
    if (!bounds) return FALSE;
    std::lock_guard<std::mutex> guard(g_lock);
    if (w != &g_frame || !g_active.load(std::memory_order_acquire) || !g_frame.valid) {
        return FALSE;
    }
    *bounds = {0, 0, g_frame.width, g_frame.height};
    return TRUE;
}
BOOL GetClassNameA(HWND w, char* name, int size) {
    if (!name || size <= 0) return FALSE;
    std::lock_guard<std::mutex> guard(g_lock);
    if (w != &g_frame || !g_active.load(std::memory_order_acquire) || !g_frame.valid) {
        name[0] = '\0';
        return FALSE;
    }
    CopyString(name, static_cast<size_t>(size),
               g_frame.windowClass[0] ? g_frame.windowClass : "LWJGL");
    return static_cast<BOOL>(strlen(name));
}
BOOL GetCursorPos(POINT* position) {
    if (!position) return FALSE;
    std::lock_guard<std::mutex> guard(g_lock);
    *position = g_frame.pointer;
    return FocusedLocked();
}
BOOL ScreenToClient(HWND w, POINT*) { return IsWindow(w); }
BOOL GetCursorInfo(CURSORINFO* info) {
    if (!info) return FALSE;
    std::lock_guard<std::mutex> guard(g_lock);
    if (!FocusedLocked()) return FALSE;
    info->ptScreenPos = g_frame.pointer;
    info->flags = g_frame.captured ? 0 : CURSOR_SHOWING;
    info->hCursor = g_frame.captured ? nullptr : &g_frame;
    return TRUE;
}
SHORT GetAsyncKeyState(int key) {
    std::lock_guard<std::mutex> guard(g_lock);
    return FocusedLocked() && key >= 0 && key < 256 && g_frame.keys[key] ? -32768 : 0;
}

LONG_PTR SetWindowLongPtrA(HWND, int, LONG_PTR) { return 0; }
LONG_PTR GetWindowLongPtrA(HWND, int) { return 0; }
LRESULT CallWindowProcA(WNDPROC, HWND, UINT, WPARAM, LPARAM) { return 0; }
HWND WindowFromDC(HDC dc) { return dc; }

HGLRC wglGetCurrentContext() {
    if (auto context = eglGetCurrentContext()) return context;
    return glXGetCurrentContext();
}
PROC wglGetProcAddress(const char* name) {
    if (eglGetCurrentContext()) return reinterpret_cast<PROC>(eglGetProcAddress(name));
    return reinterpret_cast<PROC>(glXGetProcAddress(reinterpret_cast<const GLubyte*>(name)));
}

DWORD GetWindowThreadProcessId(HWND w, DWORD* pid) {
    std::lock_guard<std::mutex> guard(g_lock);
    if (w != &g_frame || !g_active.load(std::memory_order_acquire)) return 0;
    if (pid) *pid = GetCurrentProcessId();
    const DWORD recorded = g_windowThreadId.load(std::memory_order_acquire);
    return recorded ? recorded : GetCurrentThreadId();
}

UINT SendInput(UINT count, INPUT* inputs, int) {
    if (count == 2 && inputs &&
        inputs[0].type == INPUT_MOUSE && inputs[1].type == INPUT_MOUSE &&
        (inputs[0].mi.dwFlags & MOUSEEVENTF_RIGHTDOWN) &&
        (inputs[1].mi.dwFlags & MOUSEEVENTF_RIGHTUP)) {
        auto handler = g_rightClickHandler.load(std::memory_order_acquire);
        if (handler && handler()) return 2;
    }
    return 0;
}
