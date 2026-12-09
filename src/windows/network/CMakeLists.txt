qt_add_library(quickshell-windows-network STATIC
	../../network/enums.cpp
	network.cpp
	device.cpp
	wired.cpp
	wifi.cpp
	qml.cpp
	win_backend.cpp
	nm_settings.hpp
)

qt_add_qml_module(quickshell-windows-network
	URI Quickshell.Networking
	VERSION 0.1
	DEPENDENCIES QtQml
)

qs_add_module_deps_light(quickshell-windows-network URIS Quickshell)

install_qml_module(quickshell-windows-network)

target_include_directories(quickshell-windows-network PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../../network)

target_link_libraries(quickshell-windows-network PRIVATE
	Qt::Qml iphlpapi ole32 wlanapi ws2_32
)

qs_module_pch(quickshell-windows-network SET large)

target_link_libraries(quickshell PRIVATE quickshell-windows-networkplugin)
