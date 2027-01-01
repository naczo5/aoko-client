// ImGui input from the current game frame.
#include "imgui_impl_win32.h"
#include "windows.h"

#include <time.h>
#include <string.h>

namespace {

struct PlatformState {
    void* hwnd = nullptr;
    double lastTime = 0.0;
    bool hasLastTime = false;
};

PlatformState g_platform;
bool g_prevKeys[1024] = {};

double NowSeconds() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

void PollKey(ImGuiKey key, int vk) {
    int idx = (int)key;
    if (idx < 0 || idx >= 1024) return;
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    if (down != g_prevKeys[idx]) {
        g_prevKeys[idx] = down;
        ImGui::GetIO().AddKeyEvent(key, down);
    }
}

void PollAllKeys() {
    PollKey(ImGuiKey_Tab, VK_TAB);
    PollKey(ImGuiKey_LeftArrow, VK_LEFT);
    PollKey(ImGuiKey_RightArrow, VK_RIGHT);
    PollKey(ImGuiKey_UpArrow, VK_UP);
    PollKey(ImGuiKey_DownArrow, VK_DOWN);
    PollKey(ImGuiKey_PageUp, VK_PRIOR);
    PollKey(ImGuiKey_PageDown, VK_NEXT);
    PollKey(ImGuiKey_Home, VK_HOME);
    PollKey(ImGuiKey_End, VK_END);
    PollKey(ImGuiKey_Insert, VK_INSERT);
    PollKey(ImGuiKey_Delete, VK_DELETE);
    PollKey(ImGuiKey_Backspace, VK_BACK);
    PollKey(ImGuiKey_Space, VK_SPACE);
    PollKey(ImGuiKey_Enter, VK_RETURN);
    PollKey(ImGuiKey_Escape, VK_ESCAPE);
    PollKey(ImGuiKey_LeftCtrl, VK_LCONTROL);
    PollKey(ImGuiKey_LeftShift, VK_LSHIFT);
    PollKey(ImGuiKey_LeftAlt, VK_LMENU);
    PollKey(ImGuiKey_LeftSuper, VK_LWIN);
    PollKey(ImGuiKey_RightCtrl, VK_RCONTROL);
    PollKey(ImGuiKey_RightShift, VK_RSHIFT);
    PollKey(ImGuiKey_RightAlt, VK_RMENU);
    PollKey(ImGuiKey_RightSuper, VK_RWIN);
    PollKey(ImGuiKey_Menu, VK_APPS);
    for (int i = 0; i < 10; ++i) PollKey((ImGuiKey)(ImGuiKey_0 + i), '0' + i);
    for (int i = 0; i < 26; ++i) PollKey((ImGuiKey)(ImGuiKey_A + i), 'A' + i);
    for (int i = 0; i < 24; ++i) PollKey((ImGuiKey)(ImGuiKey_F1 + i), VK_F1 + i);
    PollKey(ImGuiKey_Apostrophe, VK_OEM_7);
    PollKey(ImGuiKey_Comma, VK_OEM_COMMA);
    PollKey(ImGuiKey_Minus, VK_OEM_MINUS);
    PollKey(ImGuiKey_Period, VK_OEM_PERIOD);
    PollKey(ImGuiKey_Slash, VK_OEM_2);
    PollKey(ImGuiKey_Semicolon, VK_OEM_1);
    PollKey(ImGuiKey_Equal, VK_OEM_PLUS);
    PollKey(ImGuiKey_LeftBracket, VK_OEM_4);
    PollKey(ImGuiKey_Backslash, VK_OEM_5);
    PollKey(ImGuiKey_RightBracket, VK_OEM_6);
    PollKey(ImGuiKey_GraveAccent, VK_OEM_3);
    PollKey(ImGuiKey_CapsLock, VK_CAPITAL);
    PollKey(ImGuiKey_ScrollLock, VK_SCROLL);
    PollKey(ImGuiKey_NumLock, VK_NUMLOCK);
    PollKey(ImGuiKey_PrintScreen, VK_SNAPSHOT);
    PollKey(ImGuiKey_Pause, VK_PAUSE);
    for (int i = 0; i < 10; ++i) PollKey((ImGuiKey)(ImGuiKey_Keypad0 + i), VK_NUMPAD0 + i);
    PollKey(ImGuiKey_KeypadDecimal, VK_DECIMAL);
    PollKey(ImGuiKey_KeypadDivide, VK_DIVIDE);
    PollKey(ImGuiKey_KeypadMultiply, VK_MULTIPLY);
    PollKey(ImGuiKey_KeypadSubtract, VK_SUBTRACT);
    PollKey(ImGuiKey_KeypadAdd, VK_ADD);
    PollKey(ImGuiKey_Oem102, VK_OEM_102);
}

} // namespace

bool ImGui_ImplWin32_Init(void* hwnd) {
    ImGuiIO& io = ImGui::GetIO();
    g_platform.hwnd = hwnd;
    g_platform.lastTime = NowSeconds();
    g_platform.hasLastTime = true;
    memset(g_prevKeys, 0, sizeof(g_prevKeys));
    io.BackendPlatformName = "imgui_impl_linux_game";
    io.BackendPlatformUserData = &g_platform;
    return true;
}

bool ImGui_ImplWin32_InitForOpenGL(void* hwnd) {
    return ImGui_ImplWin32_Init(hwnd);
}

void ImGui_ImplWin32_Shutdown() {
    if (ImGui::GetCurrentContext()) {
        ImGuiIO& io = ImGui::GetIO();
        if (io.BackendPlatformUserData == &g_platform) {
            io.BackendPlatformUserData = nullptr;
            io.BackendPlatformName = nullptr;
        }
    }
    g_platform.hwnd = nullptr;
    g_platform.hasLastTime = false;
    memset(g_prevKeys, 0, sizeof(g_prevKeys));
}

void ImGui_ImplWin32_NewFrame() {
    ImGuiIO& io = ImGui::GetIO();


    double now = NowSeconds();
    if (!g_platform.hasLastTime) {
        g_platform.lastTime = now;
        g_platform.hasLastTime = true;
    }
    double dt = now - g_platform.lastTime;
    g_platform.lastTime = now;
    if (dt < 0.0) dt = 0.0;
    if (dt > 0.25) dt = 0.25;
    if (dt <= 0.0) dt = 1.0 / 60.0;
    io.DeltaTime = (float)dt;

    HWND hwnd = (HWND)g_platform.hwnd;
    if (!hwnd) {
        // Fall back to whatever window currently matches this process.
        hwnd = GetForegroundWindow();
    }
    if (hwnd) {
        RECT rc{};
        if (GetClientRect(hwnd, &rc)) {
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            if (w > 0 && h > 0) io.DisplaySize = ImVec2((float)w, (float)h);
        }
        POINT pt{};
        if (GetCursorPos(&pt)) {
            if (ScreenToClient(hwnd, &pt)) {
                io.AddMousePosEvent((float)pt.x, (float)pt.y);
            }
        }
    }

    PollAllKeys();

    bool left = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool right = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
    bool middle = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;
    io.AddMouseButtonEvent(0, left);
    io.AddMouseButtonEvent(1, right);
    io.AddMouseButtonEvent(2, middle);
    bool x1 = (GetAsyncKeyState(VK_XBUTTON1) & 0x8000) != 0;
    bool x2 = (GetAsyncKeyState(VK_XBUTTON2) & 0x8000) != 0;
    io.AddMouseButtonEvent(3, x1);
    io.AddMouseButtonEvent(4, x2);
}

LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT msg, WPARAM wParam, LPARAM) {
    // Input is polled every frame in NewFrame; only forward wheel deltas if a
    // synthetic message ever carries them.
    if (msg == WM_MOUSEWHEEL && ImGui::GetCurrentContext()) {
        int delta = (int)(short)((wParam >> 16) & 0xFFFF);
        ImGui::GetIO().AddMouseWheelEvent(0.0f, (float)delta / 120.0f);
    }
    return 0;
}

void ImGui_ImplWin32_EnableDpiAwareness() {}
float ImGui_ImplWin32_GetDpiScaleForHwnd(void*) { return 1.0f; }
float ImGui_ImplWin32_GetDpiScaleForMonitor(void*) { return 1.0f; }
void ImGui_ImplWin32_EnableAlphaCompositing(void*) {}
