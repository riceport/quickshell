set(RICEPORT_WM_SOURCE_DIR "${PROJECT_SOURCE_DIR}/external/riceport-wm" CACHE PATH "riceport-wm checkout that provides the window layout engine and riceport-wm.exe")
if (NOT EXISTS "${RICEPORT_WM_SOURCE_DIR}/CMakeLists.txt")
	message(FATAL_ERROR "riceport-wm not found at ${RICEPORT_WM_SOURCE_DIR}: run git submodule update --init or set RICEPORT_WM_SOURCE_DIR")
endif()
set(RICEPORT_WINDOW_MANAGER_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${RICEPORT_WM_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/riceport-wm")
include_directories("${RICEPORT_WM_SOURCE_DIR}/src")
set_target_properties(riceport-wm PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
install(TARGETS riceport-wm RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

qt_add_library(quickshell-windows STATIC
	util.cpp
	elevated_helper/client.cpp
	startup.cpp
	appbar.cpp
	input_mask.cpp
	focus_on_activate.cpp
	panel_window.cpp
	panel_animation.cpp
	panel_effects.cpp
	layer_rules.cpp
	blur.cpp
	blur_shapes.cpp
	keyboard_hook.cpp
	hotkeys.cpp
	focus_grab.cpp
	virtual_desktops.cpp
	window_tracker.cpp
	park_hook_host.cpp
	tiling.cpp
	window_decorations.cpp
	window_manager.cpp
	window_rules.cpp
	inactive_dim.cpp
	kill_mode.cpp
	screen_zoom.cpp
	cursor_image.cpp
	dim_plan.cpp
	window_snap.cpp
	layer_order.cpp
	layer_plan.cpp
	scratchpad.cpp
	desktop_slide.cpp
	desktop_trimmer.cpp
	dwindle_scene.cpp
	system_swipe.cpp
	touchpad_gestures.cpp
	touchpad_move.cpp
	touchpad_reader.cpp
	touchpad_swipe.cpp
	window_motion.cpp
	native_corners.cpp
	super_drag.cpp
	taskbar.cpp
	capture.cpp
	desktop_host.cpp
	desktop_drop.cpp
	video_wallpaper.cpp
	desktopentry_backend.cpp
	appicon.cpp
	system/session.cpp
	system/system_stats.cpp
	system/system_monitor.cpp
	system/brightness.cpp
	system/keyboard.cpp
	system/clipboard.cpp
	system/credentials.cpp
	system/input.cpp
	system/input_settings.cpp
	system/night_light.cpp
	system/gamma.cpp
	system/screenshot.cpp
	system/screenshot_jobs.cpp
	system/notification_settings.cpp
	system/account_age.cpp
	system/idle_power.cpp
	system/time_zones.cpp
	system/network.cpp
	system/network_wifi.cpp
	system/network_wifi_item.cpp
	system/network_connectivity.cpp
	system/wallpaper.cpp
	system/fs_utils.cpp
	system/equalizer_apo.cpp
	system/file_index.cpp
	system/terminal_colors.cpp
	system/terminal_colors_math.cpp
	system/registry_util.cpp
	system/shell_link.cpp
	system/webapps.cpp
	system/autostart.cpp
	system/app_actions.cpp
	system/window_frame.cpp
	system/calendar_ics.cpp
	system/calendar_events.cpp
	system/displays.cpp
	system/vpn_connections.cpp
	image/image_tools.cpp
	image/image_tools_backend.cpp
	image/image_tools_worker.cpp
	image/region_finder.cpp
	image/thumbnailer.cpp
	system/ocr.cpp
	system/ocr_backend.cpp
	system/ocr_worker.cpp
	system/screen_recorder.cpp
	recorder/recording.cpp
	recorder/region_capture.cpp
	recorder/mp4_writer.cpp
	recorder/audio_capture.cpp
	recorder/audio_dsp.cpp
	system/audio_visualizer.cpp
	visualizer/spectrum.cpp
	visualizer/loopback_source.cpp
)

qt_add_qml_module(quickshell-windows
	URI Quickshell.Windows
	VERSION 0.1
	DEPENDENCIES QtQuick
)

qs_add_module_deps_light(quickshell-windows Quickshell)

install_qml_module(quickshell-windows)

qt_add_resources(quickshell-windows "windows-panel-effects"
	PREFIX "/Quickshell/Windows"
	FILES shaders/panel_effect.frag.qsb
)

set(QS_AUTOSTART_NAME "illogical-impulse" CACHE STRING "Run key value and scheduled task prefix Autostart uses to start the shell itself")
set(QS_AUTOSTART_DESCRIPTION "Starts illogical-impulse (ii-windows) when you sign in." CACHE STRING "Description of the scheduled task that starts the shell itself")
set(QS_AUTOSTART_ARGS "-n -c ii" CACHE STRING "Arguments the shell's own startup entry passes to qsw.exe (empty: the config that turned it on)")
configure_file(system/autostart_config.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/autostart_config.hpp" @ONLY)

target_include_directories(quickshell-windows PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/system
	${CMAKE_CURRENT_SOURCE_DIR}/image
	${CMAKE_CURRENT_BINARY_DIR}
)

add_subdirectory(wayland)
add_subdirectory(services)
add_subdirectory(hyprland)
add_subdirectory(bluetooth)
add_subdirectory(third_party/material_color)

if (CRASH_HANDLER)
	add_subdirectory(crash)
endif()

add_library(quickshell-windows-init OBJECT init.cpp animation_timing.cpp)

add_library(quickshell-window-park SHARED park_hook/park_hook.cpp)
set_target_properties(quickshell-window-park PROPERTIES OUTPUT_NAME qs-window-park RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
string(TOLOWER "${CMAKE_C_COMPILER_ARCHITECTURE_ID}" park_arch)
if (park_arch STREQUAL "x64")
	target_sources(quickshell-window-park PRIVATE
		park_hook/minhook/src/buffer.c
		park_hook/minhook/src/hook.c
		park_hook/minhook/src/trampoline.c
		park_hook/minhook/src/hde/hde64.c
	)
	target_include_directories(quickshell-window-park PRIVATE park_hook/minhook/include)
	target_compile_definitions(quickshell-window-park PRIVATE QS_PARK_HAS_MINHOOK)
endif()
target_compile_definitions(quickshell-window-park PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(quickshell-window-park PRIVATE user32 advapi32 comctl32)

if (park_arch STREQUAL "x64")
	add_library(quickshell-dwm-clip SHARED
		dwm_clip/clip_dll.cpp
		park_hook/minhook/src/buffer.c
		park_hook/minhook/src/hook.c
		park_hook/minhook/src/trampoline.c
		park_hook/minhook/src/hde/hde64.c
	)
	set_target_properties(quickshell-dwm-clip PROPERTIES
		OUTPUT_NAME qs-dwm-clip RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
	target_include_directories(quickshell-dwm-clip PRIVATE
		park_hook/minhook/include park_hook/minhook/src/hde)
	target_compile_definitions(quickshell-dwm-clip PRIVATE
		UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
	target_link_libraries(quickshell-dwm-clip PRIVATE user32 advapi32)

	add_executable(quickshell-dwm-clip-host
		dwm_clip/clip_host.cpp dwm_clip/symbols.cpp park_hook/minhook/src/hde/hde64.c)
	set_target_properties(quickshell-dwm-clip-host PROPERTIES
		OUTPUT_NAME qs-dwm-clip-host RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
	target_include_directories(quickshell-dwm-clip-host PRIVATE park_hook/minhook/src/hde)
	target_compile_definitions(quickshell-dwm-clip-host PRIVATE
		UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
	target_link_libraries(quickshell-dwm-clip-host PRIVATE dbghelp winhttp advapi32 shell32 ole32)

	add_executable(quickshell-dwm-clip-geometry-test dwm_clip/geometry_test.cpp)
	target_compile_definitions(quickshell-dwm-clip-geometry-test PRIVATE
		UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

add_executable(quickshell-window-helper WIN32 elevated_helper/helper_main.cpp)
set_target_properties(quickshell-window-helper PROPERTIES OUTPUT_NAME qs-window-helper RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(quickshell-window-helper PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(quickshell-window-helper PRIVATE advapi32 user32 ole32)

target_link_libraries(quickshell-windows PRIVATE
	Riceport::WindowLayout
	Qt::Quick
	Qt::QuickPrivate
	Qt::Network
	quickshell-windows-services
	user32
	shell32
	dwmapi
	dcomp
	d3dcompiler
	magnification
	gdi32
	advapi32
	bcrypt
	powrprof
	winmm
	wtsapi32
	dxva2
	hid
	pdh
	wbemuuid
	ole32
	oleaut32
	uuid
	windowsapp
	runtimeobject
	d3d11
	dxgi
	wlanapi
	iphlpapi
	netapi32
	rasapi32
	CoreMessaging
	material-color
	mfplat
	mfreadwrite
	mfuuid
	delayimp
)
target_link_libraries(quickshell-windows-init PRIVATE Qt::Quick Qt::QuickPrivate Qt::Qml)
set_source_files_properties(animation_timing.cpp PROPERTIES COMPILE_DEFINITIONS QT_STATICPLUGIN)

qs_module_pch(quickshell-windows SET large)

target_link_libraries(quickshell PRIVATE quickshell-windowsplugin quickshell-windows-init)

set(QS_WINDOWS_DELAYLOAD
	mfplat
	mfreadwrite
	dxva2
	pdh
	winmm
	CoreMessaging
	wlanapi
	iphlpapi
	netapi32
	rasapi32
	version
	powrprof
	d3d11
	dxgi
)

foreach(exe quickshell quickshell-gui)
	if (TARGET ${exe})
		foreach(dll ${QS_WINDOWS_DELAYLOAD})
			target_link_options(${exe} PRIVATE /DELAYLOAD:${dll}.dll)
		endforeach()
	endif()
endforeach()

