qt_add_library(quickshell-windows-hyprland STATIC
	connection.cpp
	requests.cpp
	monitor.cpp
	workspace.cpp
	hyprland_toplevel.cpp
	wm_link.cpp
	qml.cpp
)

qt_add_qml_module(quickshell-windows-hyprland
	URI Quickshell.Hyprland
	VERSION 0.1
	DEPENDENCIES QtQuick
	QML_FILES
		qml/GlobalShortcut.qml
		qml/HyprlandFocusGrab.qml
)

qs_add_module_deps_light(quickshell-windows-hyprland Quickshell Quickshell.Wayland Quickshell.Windows)

install_qml_module(quickshell-windows-hyprland)

target_link_libraries(quickshell-windows-hyprland PRIVATE
	Qt::Quick quickshell-build quickshell-core quickshell-windows quickshell-windows-wayland riceport-ipc user32 shell32 advapi32
)

qs_module_pch(quickshell-windows-hyprland SET large)

target_link_libraries(quickshell PRIVATE quickshell-windows-hyprlandplugin)
