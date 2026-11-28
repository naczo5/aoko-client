@echo off
pushd "%~dp0"
set "GXX=C:\mingw64\mingw64\bin\g++.exe"
if defined AOKO_GXX set "GXX=%AOKO_GXX%"
set "JAVA_INC=C:/Program Files/Java/jdk-17/include"
if defined JAVA_HOME set "JAVA_INC=%JAVA_HOME:\=/%/include"
"%GXX%" -m64 -std=c++11 -shared -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -o bridge_261.dll src/main/cpp/bridge_261.cpp src/main/cpp/nick_hider_jvmti.cpp src/main/cpp/anti_debuff_jvmti.cpp src/main/cpp/kill_aura_premotion.cpp src/main/cpp/render_backend.cpp src/main/cpp/gl_loader.cpp src/main/cpp/jni_core/helper_bridge.cpp src/main/cpp/jni_core/session_helper_bridge.cpp src/main/cpp/imgui/imgui.cpp src/main/cpp/imgui/imgui_draw.cpp src/main/cpp/imgui/imgui_tables.cpp src/main/cpp/imgui/imgui_widgets.cpp src/main/cpp/imgui/imgui_impl_win32.cpp src/main/cpp/imgui/imgui_impl_opengl3.cpp src/main/cpp/imgui/imgui_impl_vulkan.cpp src/main/cpp/imgui/minhook_src/buffer.c src/main/cpp/imgui/minhook_src/hook.c src/main/cpp/imgui/minhook_src/trampoline.c src/main/cpp/imgui/minhook_src/hde/hde64.c -I"%JAVA_INC%" -I"%JAVA_INC%/win32" -I"src/main/cpp" -I"src/main/cpp/imgui" -I"src/main/cpp/vulkan" -I"src/main/cpp/imgui/minhook_src" -I"src/main/cpp/imgui/minhook_src/include" -lws2_32 -lopengl32 -lgdi32 -ldwmapi -static-libgcc -static-libstdc++ -Wl,--add-stdcall-alias
if %errorlevel% neq 0 exit /b %errorlevel%
echo Compilation successful!
popd
