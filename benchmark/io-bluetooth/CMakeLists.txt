add_executable(io_bluetooth_tests client-tests.cc)
target_link_libraries(io_bluetooth_tests PRIVATE XOS::Bluetooth)
add_test(NAME io_bluetooth_client COMMAND io_bluetooth_tests)
