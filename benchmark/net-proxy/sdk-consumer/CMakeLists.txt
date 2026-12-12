cmake_minimum_required(VERSION 3.20)
project(NetProxySdkConsumer LANGUAGES CXX)

find_package(XOSNetProxy 0.2 CONFIG REQUIRED)

option(NET_PROXY_REQUIRE_GSETTINGS "Require the native GNOME proxy regression tests" OFF)
if(NET_PROXY_REQUIRE_GSETTINGS AND (NOT XOSNetProxy_WITH_GSETTINGS OR CMAKE_CROSSCOMPILING))
    message(FATAL_ERROR "The GNOME proxy release check requires a native GSettings SDK build.")
endif()

enable_testing()
add_executable(net_proxy_sdk_consumer net-proxy-tests.cc)
target_link_libraries(net_proxy_sdk_consumer PRIVATE XOS::NetProxy)
if(XOSNetProxy_SYSTEM MATCHES "^(emscripten|wasi|generic)$")
    target_compile_definitions(net_proxy_sdk_consumer PRIVATE XOS_NET_PROXY_TEST_PORTABLE)
elseif(XOSNetProxy_SYSTEM MATCHES "^(macos|linux|bsd|freebsd|netbsd|openbsd|dragonfly|solaris|aix|haiku|cygwin|qnx)$")
    target_compile_definitions(net_proxy_sdk_consumer PRIVATE XOS_NET_PROXY_TEST_POSIX)
endif()
if(XOSNetProxy_SYSTEM MATCHES "^(android|ohos|ios|tvos|watchos|visionos|solaris|aix|haiku|cygwin|qnx)$")
    target_compile_definitions(net_proxy_sdk_consumer PRIVATE XOS_NET_PROXY_TEST_HOST)
endif()
add_test(NAME net_proxy_installed COMMAND net_proxy_sdk_consumer)
set_tests_properties(net_proxy_installed PROPERTIES TIMEOUT 15)

if(XOSNetProxy_WITH_GSETTINGS AND NOT CMAKE_CROSSCOMPILING)
    find_program(GLIB_COMPILE_SCHEMAS glib-compile-schemas REQUIRED)
    set(_compatible "${CMAKE_CURRENT_BINARY_DIR}/gnome-compatible")
    set(_incompatible "${CMAKE_CURRENT_BINARY_DIR}/gnome-incompatible")
    file(MAKE_DIRECTORY "${_compatible}" "${_incompatible}")
    configure_file(gnome-proxy.gschema.xml "${_compatible}/gnome-proxy.gschema.xml" COPYONLY)
    file(READ "${_compatible}/gnome-proxy.gschema.xml" _schema)
    string(REPLACE
        [=[type="i"><range min="0" max="65535"/><default>8080</default>]=]
        [=[type="s"><default>'8080'</default>]=] _wrong_type "${_schema}")
    file(WRITE "${_incompatible}/gnome-proxy.gschema.xml" "${_wrong_type}")
    foreach(_directory IN ITEMS "${_compatible}" "${_incompatible}")
        execute_process(COMMAND "${GLIB_COMPILE_SCHEMAS}" --strict "${_directory}"
                        COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
    add_executable(net_proxy_gnome_sdk_consumer gnome-proxy-tests.cc)
    target_link_libraries(net_proxy_gnome_sdk_consumer PRIVATE XOS::NetProxy)
    add_test(NAME net_proxy_gnome_restore
             COMMAND net_proxy_gnome_sdk_consumer "${_compatible}" compatible)
    add_test(NAME net_proxy_gnome_incompatible_schema
             COMMAND net_proxy_gnome_sdk_consumer "${_incompatible}" incompatible)
    set_tests_properties(net_proxy_gnome_restore net_proxy_gnome_incompatible_schema
                         PROPERTIES TIMEOUT 15 ENVIRONMENT "G_DEBUG=fatal-warnings")
endif()

if(XOSNetProxy_SYSTEM MATCHES "^(macos|ios|tvos|visionos|watchos)$")
    enable_language(OBJCXX)
    add_executable(net_proxy_apple_sdk_consumer apple-flow.mm)
    set_target_properties(net_proxy_apple_sdk_consumer PROPERTIES
        OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED ON)
    target_compile_options(net_proxy_apple_sdk_consumer PRIVATE -fobjc-arc)
    target_link_libraries(net_proxy_apple_sdk_consumer PRIVATE XOS::NetProxy)
    add_test(NAME net_proxy_apple_installed COMMAND net_proxy_apple_sdk_consumer)
    set_tests_properties(net_proxy_apple_installed PROPERTIES TIMEOUT 15)
endif()
