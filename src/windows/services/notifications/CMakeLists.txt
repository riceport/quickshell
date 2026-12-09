qt_add_library(quickshell-windows-notifications STATIC
	notification.cpp
	notify_send.cpp
	server.cpp
	toast_mirror.cpp
	toast_worker.cpp
	qml.cpp
)

qt_add_qml_module(quickshell-windows-notifications
	URI Quickshell.Services.Notifications
	VERSION 0.1
	DEPENDENCIES QtQml
)

qs_add_module_deps_light(quickshell-windows-notifications URIS Quickshell)

install_qml_module(quickshell-windows-notifications)

target_link_libraries(quickshell-windows-notifications PRIVATE
	Qt::Quick Qt::Gui quickshell-core quickshell-windows windowsapp runtimeobject
)

qs_module_pch(quickshell-windows-notifications SET large)

target_link_libraries(quickshell PRIVATE quickshell-windows-notificationsplugin)

add_executable(notify-send notify_send_cli.cpp)
set_target_properties(notify-send PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_features(notify-send PRIVATE cxx_std_20)
target_link_libraries(notify-send PRIVATE user32)
