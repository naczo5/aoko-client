#pragma once
#include "transport/state_json.h"
#include <jni.h>
#include <windows.h>

typedef void (*LinuxLogFn)(const char* msg);

// Called by bridge MainThread (launched automatically from the .so constructor).
bool StartLinuxBridge(JavaVM* vm);
JavaVM* FindLinuxJvm(LinuxLogFn log);
bool InstallLinuxFrameHooks(LinuxLogFn log);
void ShutdownLinuxFrameHooks();
void RenderLinuxFrame(HWND window);
void WriteLinuxWindow(lc::transport::JsonObjectWriter& out);
bool LinuxIsSdlBackend();
void* LinuxFindLoadedLibrary(const char* baseNameNeedle);
void* LinuxGetGlfwSymbol(const char* name);
void LinuxSetRightClickHandler(bool (*handler)());
void LinuxNoteBridgeDir(const char* dir);
