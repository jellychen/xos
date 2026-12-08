cmake_minimum_required(VERSION 3.20)
project(link_probe VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(XOS_LINK_PROBE_BUILD_TESTS "Build native loopback tests when a backend is available" OFF)
option(XOS_LINK_PROBE_REQUIRE_LOOPBACK "Require IPv4 and IPv6 TCP and ICMP in loopback tests" OFF)

add_library(link-probe STATIC link-probe.cc hop.cc system-support.cc)
add_library(XOS::LinkProbe ALIAS link-probe)
target_compile_features(link-probe PUBLIC cxx_std_20)
target_include_directories(link-probe PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
set_target_properties(link-probe PROPERTIES
    EXPORT_NAME LinkProbe OUTPUT_NAME xos_link_probe
    CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

set(link_probe_with_threads OFF)

if(WIN32)
    set(link_probe_with_threads ON)
    target_sources(link-probe PRIVATE backend/host-resolution.cc backend/native-loop.cc backend/reactor.cc backend/socket.cc backend/windows/icmp.cc)
    target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_NATIVE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(link-probe PUBLIC iphlpapi ws2_32)
else()
    if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|OHOS|HarmonyOS|OpenHarmony)$")
        set(link_probe_platform linux)
    elseif(APPLE)
        set(link_probe_platform darwin)
    elseif(CMAKE_SYSTEM_NAME MATCHES "^(FreeBSD|OpenBSD|NetBSD|DragonFly)$")
        set(link_probe_platform bsd)
    elseif(UNIX)
        # Other Unix targets can use the shared raw ICMP backend when the SDK provides its ABI.
        include(CheckCXXSourceCompiles)
        check_cxx_source_compiles([=[
            #include <sys/socket.h>
            #include <netinet/in.h>
            #include <netinet/ip.h>
            #include <netinet/ip_icmp.h>
            #include <netinet/icmp6.h>
            #include <arpa/inet.h>
            #include <netdb.h>
            #include <sys/event.h>
            int main() {
                sockaddr_in6 address{};
                return kqueue() +
                    inet_pton(AF_INET6, "::1", &address.sin6_addr) +
                    ICMP_TIMXCEED + ICMP6_TIME_EXCEEDED;
            }
        ]=] XOS_LINK_PROBE_HAS_UNIX_ICMP)
        if(XOS_LINK_PROBE_HAS_UNIX_ICMP)
            set(link_probe_platform bsd)
        endif()
    endif()
    if(link_probe_platform)
        set(link_probe_with_threads ON)
        target_sources(link-probe PRIVATE backend/host-resolution.cc backend/native-loop.cc backend/reactor.cc backend/socket.cc backend/posix/icmp.cc
                       backend/posix/packet.cc backend/${link_probe_platform}/icmp-socket.cc)
        target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_NATIVE)
        if(link_probe_platform STREQUAL "linux")
            target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_LINUX_ERROR_QUEUE XOS_LINK_PROBE_EPOLL)
        endif()
    endif()
endif()

if(link_probe_with_threads)
    find_package(Threads REQUIRED)
    find_package(c-ares 1.34.9 CONFIG REQUIRED)
    if(TARGET c-ares::cares_static)
        target_link_libraries(link-probe PUBLIC Threads::Threads c-ares::cares_static)
    else()
        target_link_libraries(link-probe PUBLIC Threads::Threads c-ares::cares)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    # The default WASI libc++ runtime does not supply the C++ exception ABI.
    target_compile_options(link-probe PRIVATE -fno-exceptions)
endif()

if(XOS_LINK_PROBE_BUILD_TESTS)
    enable_testing()
    if(link_probe_with_threads)
        add_executable(link_probe_tests ../../benchmark/link-probe/link-probe-tests.cc)
        target_link_libraries(link_probe_tests PRIVATE XOS::LinkProbe)
        if(WIN32)
            target_compile_definitions(link_probe_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        endif()
        if(XOS_LINK_PROBE_REQUIRE_LOOPBACK)
            add_test(NAME link_probe_loopback COMMAND link_probe_tests --require-loopback)
        else()
            add_test(NAME link_probe_loopback COMMAND link_probe_tests)
        endif()
        set_tests_properties(link_probe_loopback PROPERTIES TIMEOUT 30)
    elseif(XOS_LINK_PROBE_REQUIRE_LOOPBACK)
        message(FATAL_ERROR "The target has no native Link Probe backend for strict loopback tests")
    endif()
endif()

set(link_probe_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSLinkProbe")
configure_package_config_file(cmake/XOSLinkProbeConfig.cmake.in XOSLinkProbeConfig.cmake
    INSTALL_DESTINATION "${link_probe_package_dir}")
write_basic_package_version_file(XOSLinkProbeConfigVersion.cmake
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMinorVersion)

install(TARGETS link-probe EXPORT XOSLinkProbeTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES link-probe.h options.h result.h hop.h sample.h statistics.h system-support.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/link-probe")
install(FILES ../../common/types/system-support.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/types")
install(FILES ../../common/thread/stop-token.h ../../common/thread/stop-token-value.h
    ../../common/thread/stop-source.h ../../common/thread/stop-state.h
    ../../common/thread/stop-callback.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/thread")
install(EXPORT XOSLinkProbeTargets NAMESPACE XOS:: DESTINATION "${link_probe_package_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/XOSLinkProbeConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/XOSLinkProbeConfigVersion.cmake"
    DESTINATION "${link_probe_package_dir}")
