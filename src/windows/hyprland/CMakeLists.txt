qt_add_library(quickshell-windows-hyprland-ipc STATIC
	ipc/connection.cpp
	ipc/monitor.cpp
	ipc/workspace.cpp
	ipc/qml.cpp
	ipc/toplevel_mapping.cpp
	ipc/hyprland_toplevel.cpp
)

qt_add_qml_module(quickshell-windows-hyprland-ipc
	URI Quickshell.Hyprland._Ipc
	VERSION 0.1
	DEPENDENCIES QtQuick
)

qs_add_module_deps_light(quickshell-windows-hyprland-ipc URIS Quickshell Quickshell.Wayland)

install_qml_module(quickshell-windows-hyprland-ipc)

target_include_directories(quickshell-windows-hyprland-ipc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ipc)

target_link_libraries(quickshell-windows-hyprland-ipc PRIVATE
	Qt::Quick Qt::Network quickshell-core quickshell-windows quickshell-windows-wayland
)

qs_module_pch(quickshell-windows-hyprland-ipc SET large)

target_link_libraries(quickshell PRIVATE quickshell-windows-hyprland-ipcplugin)

qt_add_library(quickshell-windows-hyprland STATIC)

qt_add_qml_module(quickshell-windows-hyprland
	URI Quickshell.Hyprland
	VERSION 0.1
	DEPENDENCIES QtQuick
	IMPORTS Quickshell.Hyprland._Ipc
	QML_FILES
		qml/GlobalShortcut.qml
		qml/HyprlandFocusGrab.qml
)

qs_add_module_deps_light(quickshell-windows-hyprland URIS Quickshell Quickshell.Windows)

install_qml_module(quickshell-windows-hyprland)

target_link_libraries(quickshell PRIVATE quickshell-windows-hyprlandplugin)
