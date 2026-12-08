cmake_minimum_required(VERSION 3.20)
project(NetProxySdkConsumer LANGUAGES CXX)

find_package(XOSNetProxy 0.2 CONFIG REQUIRED)

enable_testing()
add_executable(net_proxy_sdk_consumer net-proxy-tests.cc)
target_link_libraries(net_proxy_sdk_consumer PRIVATE XOS::NetProxy)
if(CMAKE_SYSTEM_NAME MATCHES "^(Darwin|Linux|FreeBSD|NetBSD|OpenBSD|DragonFly)$")
    target_compile_definitions(net_proxy_sdk_consumer PRIVATE XOS_NET_PROXY_TEST_POSIX)
endif()
add_test(NAME net_proxy_installed COMMAND net_proxy_sdk_consumer)
set_tests_properties(net_proxy_installed PROPERTIES TIMEOUT 15)

if(CMAKE_SYSTEM_NAME MATCHES "^(Darwin|iOS|tvOS|visionOS)$")
    enable_language(OBJCXX)
    add_executable(net_proxy_apple_sdk_consumer apple-flow.mm)
    set_target_properties(net_proxy_apple_sdk_consumer PROPERTIES
        OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
    target_compile_options(net_proxy_apple_sdk_consumer PRIVATE -fobjc-arc)
    target_link_libraries(net_proxy_apple_sdk_consumer PRIVATE XOS::NetProxy)
    add_test(NAME net_proxy_apple_installed COMMAND net_proxy_apple_sdk_consumer)
    set_tests_properties(net_proxy_apple_installed PROPERTIES TIMEOUT 15)
endif()
