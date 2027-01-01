@echo off
setlocal
cd /d "%~dp0"

set "GPP=C:\mingw64\mingw64\bin\g++.exe"
if defined AOKO_GXX set "GPP=%AOKO_GXX%"
if not exist "%GPP%" (
    echo [NativeTests] ERROR: compiler not found at %GPP%
    exit /b 1
)

REM jni.h is needed by the accountCommand/serverCommand wire test.
set "JAVA_INC=C:/Program Files/Java/jdk-17/include"
if defined JAVA_HOME set "JAVA_INC=%JAVA_HOME:\=/%/include"

if not exist "tests" mkdir "tests"

echo [NativeTests] Building auto_rod_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\auto_rod_core_tests.exe tests\auto_rod_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running auto_rod_core_tests.exe...
tests\auto_rod_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building auto_tool_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\auto_tool_core_tests.exe tests\auto_tool_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running auto_tool_core_tests.exe...
tests\auto_tool_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building auto_totem_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\auto_totem_core_tests.exe tests\auto_totem_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running auto_totem_core_tests.exe...
tests\auto_totem_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building json_config_reader_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\json_config_reader_tests.exe tests\json_config_reader_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running json_config_reader_tests.exe...
tests\json_config_reader_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building bounded_newline_buffer_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\bounded_newline_buffer_tests.exe tests\bounded_newline_buffer_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running bounded_newline_buffer_tests.exe...
tests\bounded_newline_buffer_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building transport_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -I"%JAVA_INC%" -I"%JAVA_INC%/win32" -Isrc/main/cpp -o tests\transport_tests.exe tests\transport_tests.cpp src\main\cpp\transport\action_ack.cpp src\main\cpp\transport\connection.cpp src\main\cpp\transport\socket_server.cpp src\main\cpp\transport\state_json.cpp -lws2_32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running transport_tests.exe...
tests\transport_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building telemetry_schedule_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\telemetry_schedule_tests.exe tests\telemetry_schedule_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running telemetry_schedule_tests.exe...
tests\telemetry_schedule_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building native_perf_diagnostics_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\native_perf_diagnostics_tests.exe tests\native_perf_diagnostics_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running native_perf_diagnostics_tests.exe...
tests\native_perf_diagnostics_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building mapping_probe_gate_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\mapping_probe_gate_tests.exe tests\mapping_probe_gate_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running mapping_probe_gate_tests.exe...
tests\mapping_probe_gate_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building exclusive_resource_arbiter_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\exclusive_resource_arbiter_tests.exe tests\exclusive_resource_arbiter_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running exclusive_resource_arbiter_tests.exe...
tests\exclusive_resource_arbiter_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building chunk_scan_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\chunk_scan_tests.exe tests\chunk_scan_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running chunk_scan_tests.exe...
tests\chunk_scan_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building block_esp_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\block_esp_tests.exe tests\block_esp_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running block_esp_tests.exe...
tests\block_esp_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building chest_esp_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\chest_esp_tests.exe tests\chest_esp_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running chest_esp_tests.exe...
tests\chest_esp_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building bedplates_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\bedplates_tests.exe tests\bedplates_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running bedplates_tests.exe...
tests\bedplates_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building nick_hider_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\nick_hider_tests.exe tests\nick_hider_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running nick_hider_tests.exe...
tests\nick_hider_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building vk_overlay_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\vk_overlay_tests.exe tests\vk_overlay_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running vk_overlay_tests.exe...
tests\vk_overlay_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building silent_aura_aim_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\silent_aura_aim_tests.exe tests\silent_aura_aim_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running silent_aura_aim_tests.exe...
tests\silent_aura_aim_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building kill_aura_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\kill_aura_core_tests.exe tests\kill_aura_core_tests.cpp src/main/cpp/modules/kill_aura.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running kill_aura_core_tests.exe...
tests\kill_aura_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building classfile_entry_injector_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\classfile_entry_injector_tests.exe tests\classfile_entry_injector_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running classfile_entry_injector_tests.exe...
tests\classfile_entry_injector_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building effect_check_rewriter_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\effect_check_rewriter_tests.exe tests\effect_check_rewriter_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running effect_check_rewriter_tests.exe...
tests\effect_check_rewriter_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building aim_assist_projection_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\aim_assist_projection_tests.exe tests\aim_assist_projection_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running aim_assist_projection_tests.exe...
tests\aim_assist_projection_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building throwpot_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\throwpot_core_tests.exe tests\throwpot_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running throwpot_core_tests.exe...
tests\throwpot_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building fight_status_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\fight_status_core_tests.exe tests\fight_status_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running fight_status_core_tests.exe...
tests\fight_status_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building reach_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\reach_core_tests.exe tests\reach_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running reach_core_tests.exe...
tests\reach_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building fireball_warning_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\fireball_warning_tests.exe tests\fireball_warning_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running fireball_warning_tests.exe...
tests\fireball_warning_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building reach_bytecode_injector_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\reach_bytecode_injector_tests.exe tests\reach_bytecode_injector_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running reach_bytecode_injector_tests.exe...
tests\reach_bytecode_injector_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building beta_modules_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\beta_modules_tests.exe tests\beta_modules_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running beta_modules_tests.exe...
tests\beta_modules_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building sprint_wtap_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\sprint_wtap_core_tests.exe tests\sprint_wtap_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running sprint_wtap_core_tests.exe...
tests\sprint_wtap_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building jump_reset_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\jump_reset_core_tests.exe tests\jump_reset_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running jump_reset_core_tests.exe...
tests\jump_reset_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building account_command_router_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -I"%JAVA_INC%" -I"%JAVA_INC%/win32" -Isrc/main/cpp -o tests\account_command_router_tests.exe tests\account_command_router_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running account_command_router_tests.exe...
tests\account_command_router_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building session_helper_format_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -I"%JAVA_INC%" -I"%JAVA_INC%/win32" -Isrc/main/cpp -o tests\session_helper_format_tests.exe tests\session_helper_format_tests.cpp src\main\cpp\jni_core\session_helper_bridge.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running session_helper_format_tests.exe...
tests\session_helper_format_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building bedplates_publish_differential_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\bedplates_publish_differential_tests.exe tests\bedplates_publish_differential_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running bedplates_publish_differential_tests.exe...
tests\bedplates_publish_differential_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building calamus_189_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\calamus_189_tests.exe tests\calamus_189_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running calamus_189_tests.exe...
tests\calamus_189_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building overlay_ui_tests.exe...
set "IMGUI=src/main/cpp/imgui"
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -I"%IMGUI%" -I"src/main/cpp" -o tests\overlay_ui_tests.exe tests\overlay_ui_tests.cpp src/main/cpp/modules/overlays/overlay_theme.cpp src/main/cpp/modules/overlays/overlay_cards.cpp src/main/cpp/modules/overlays/overlay_hud.cpp src/main/cpp/modules/overlays/overlay_mascots.cpp src/main/cpp/transport/config_parse.cpp "%IMGUI%/imgui.cpp" "%IMGUI%/imgui_draw.cpp" "%IMGUI%/imgui_tables.cpp" "%IMGUI%/imgui_widgets.cpp" -lgdi32 -limm32 -ldwmapi
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running overlay_ui_tests.exe...
tests\overlay_ui_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building auto_mace_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\auto_mace_core_tests.exe tests\auto_mace_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running auto_mace_core_tests.exe...
tests\auto_mace_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building display_health_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\display_health_tests.exe tests\display_health_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running display_health_tests.exe...
tests\display_health_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building render_frame_snapshot_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\render_frame_snapshot_tests.exe tests\render_frame_snapshot_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running render_frame_snapshot_tests.exe...
tests\render_frame_snapshot_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building render_frame_bytecode_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\render_frame_bytecode_tests.exe tests\render_frame_bytecode_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running render_frame_bytecode_tests.exe...
tests\render_frame_bytecode_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building auto_crystal_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\auto_crystal_core_tests.exe tests\auto_crystal_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running auto_crystal_core_tests.exe...
tests\auto_crystal_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building anchor_aura_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\anchor_aura_core_tests.exe tests\anchor_aura_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running anchor_aura_core_tests.exe...
tests\anchor_aura_core_tests.exe
echo [NativeTests] Building block_in_core_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\block_in_core_tests.exe tests\block_in_core_tests.cpp
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running block_in_core_tests.exe...
tests\block_in_core_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building game_foundation_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\game_foundation_tests.exe tests\game_foundation_tests.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running game_foundation_tests.exe...
tests\game_foundation_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building movement_modules_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\movement_modules_tests.exe tests\movement_modules_tests.cpp src/main/cpp/modules/speed_bridge.cpp src/main/cpp/modules/sprint_wtap.cpp src/main/cpp/modules/jump_reset.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running movement_modules_tests.exe...
tests\movement_modules_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building slice3_modules_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -I"%JAVA_INC%" -I"%JAVA_INC%/win32" -o tests\slice3_modules_tests.exe src/main/cpp/modules/backtrack.cpp tests\slice3_modules_tests.cpp src/main/cpp/modules/auto_tool.cpp src/main/cpp/modules/velocity.cpp src/main/cpp/modules/anti_debuff.cpp src/main/cpp/modules/reach.cpp src/main/cpp/modules/auto_rod.cpp src/main/cpp/modules/throw_pot.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running slice3_modules_tests.exe...
tests\slice3_modules_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building block_in_module_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\block_in_module_tests.exe tests\block_in_module_tests.cpp src/main/cpp/modules/block_in.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running block_in_module_tests.exe...
tests\block_in_module_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building clutch_module_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -o tests\clutch_module_tests.exe tests\clutch_module_tests.cpp src/main/cpp/modules/clutch.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running clutch_module_tests.exe...
tests\clutch_module_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building visual_utility_modules_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -Isrc/main/cpp/imgui -o tests\visual_utility_modules_tests.exe tests\visual_utility_modules_tests.cpp src/main/cpp/modules/no_jump_delay.cpp src/main/cpp/modules/fullbright.cpp src/main/cpp/modules/module_host.cpp src/main/cpp/transport/config_parse.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running visual_utility_modules_tests.exe...
tests\visual_utility_modules_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building notifications_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\notifications_tests.exe tests\notifications_tests.cpp src/main/cpp/modules/auto_rod.cpp src/main/cpp/modules/throw_pot.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running notifications_tests.exe...
tests\notifications_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building freecam_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\freecam_tests.exe tests\freecam_tests.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running freecam_tests.exe...
tests\freecam_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building freecam_module_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -Isrc/main/cpp/imgui -o tests\freecam_module_tests.exe tests\freecam_module_tests.cpp src/main/cpp/modules/freecam.cpp src/main/cpp/transport/config_parse.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running freecam_module_tests.exe...
tests\freecam_module_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Building base_finder_tests.exe...
"%GPP%" -m64 -std=c++11 -O2 -static-libgcc -static-libstdc++ -Isrc/main/cpp -o tests\base_finder_tests.exe tests\base_finder_tests.cpp -lws2_32 -lgdi32
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] Running base_finder_tests.exe...
tests\base_finder_tests.exe
if %errorlevel% neq 0 exit /b %errorlevel%

echo [NativeTests] All native harness tests passed.
exit /b 0

