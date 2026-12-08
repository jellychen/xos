cmake_minimum_required(VERSION 3.20)
project(link_probe_consumer LANGUAGES CXX)

find_package(XOSLinkProbe 0.1 CONFIG REQUIRED)
add_executable(link_probe_consumer main.cc)
target_link_libraries(link_probe_consumer PRIVATE XOS::LinkProbe)
if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    target_compile_options(link_probe_consumer PRIVATE -fno-exceptions)
endif()

enable_testing()
add_test(NAME link_probe_installed_sdk COMMAND link_probe_consumer)
set_tests_properties(link_probe_installed_sdk PROPERTIES TIMEOUT 10)
