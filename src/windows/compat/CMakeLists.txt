add_executable(nmcli nmcli.cpp)
set_target_properties(nmcli PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_features(nmcli PRIVATE cxx_std_20)
target_compile_definitions(nmcli PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(nmcli PRIVATE iphlpapi ole32 uuid wlanapi ws2_32)

add_executable(xdg-open xdg_open.cpp)
set_target_properties(xdg-open PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_features(xdg-open PRIVATE cxx_std_20)
target_compile_definitions(xdg-open PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(xdg-open PRIVATE shell32 shlwapi)

configure_file(matugen "${CMAKE_BINARY_DIR}/matugen" @ONLY NEWLINE_STYLE UNIX)

qt_add_executable(cliphist clipboard_cli.cpp)
set_target_properties(cliphist PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_features(cliphist PRIVATE cxx_std_20)
target_compile_definitions(cliphist PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(cliphist PRIVATE Qt::Gui)
add_custom_command(TARGET cliphist POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:cliphist>" "${CMAKE_BINARY_DIR}/wl-copy.exe"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:cliphist>" "${CMAKE_BINARY_DIR}/wl-paste.exe"
)

qt_add_executable(ddcutil ddcutil.cpp)
set_target_properties(ddcutil PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_features(ddcutil PRIVATE cxx_std_20)
target_link_libraries(ddcutil PRIVATE Qt::Gui Riceport::WindowPlatform dxva2)
add_custom_command(TARGET ddcutil POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:ddcutil>" "${CMAKE_BINARY_DIR}/brightnessctl.exe"
)
