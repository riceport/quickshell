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
