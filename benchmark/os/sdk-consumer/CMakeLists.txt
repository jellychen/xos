cmake_minimum_required(VERSION 3.20)
project(NXROsSdkSmoke LANGUAGES CXX)

find_package(NXROs CONFIG REQUIRED)
add_executable(os_sdk_smoke main.cc)
target_link_libraries(os_sdk_smoke PRIVATE XOS::os)
enable_testing()
add_test(NAME os_sdk_smoke COMMAND os_sdk_smoke)
