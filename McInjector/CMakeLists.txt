cmake_minimum_required(VERSION 3.24)
project(AokoLinux LANGUAGES C CXX)
find_package(JNI REQUIRED COMPONENTS JVM)
find_package(OpenGL REQUIRED)
set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(cpp "${CMAKE_CURRENT_SOURCE_DIR}/src/main/cpp")
include_directories("${cpp}/linux_compat" ${JNI_INCLUDE_DIRS} "${cpp}" "${cpp}/imgui")
add_compile_definitions(IMGUI_IMPL_VULKAN_NO_PROTOTYPES)
# Keep version-specific module selection in one place with the Windows builds.
function(bridge name output)
    set(spec "${CMAKE_CURRENT_SOURCE_DIR}/${name}.bat")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spec}")
    file(READ "${spec}" contents)
    string(REGEX MATCHALL "src/main/cpp/[^ \r\n]+[.]cpp" units "${contents}")
    list(FILTER units EXCLUDE REGEX "/imgui_impl_win32[.]cpp$")
    add_library(aoko_${name} SHARED ${units}
        ${cpp}/imgui/minhook_src/hde/hde64.c
        ${cpp}/linux_compat/inline_hook.cpp
        ${cpp}/linux_compat/platform.cpp
        ${cpp}/linux_compat/linux_imgui_win32.cpp
        ${cpp}/linux_compat/frame.cpp)
    target_link_libraries(aoko_${name} PRIVATE OpenGL::GL EGL dl pthread)
    target_link_options(aoko_${name} PRIVATE -Wl,-z,defs)
    set_target_properties(aoko_${name} PROPERTIES PREFIX "" OUTPUT_NAME "${output}")
endfunction()
bridge(build bridge)
bridge(build_261 bridge_261)
