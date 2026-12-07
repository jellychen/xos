cmake_minimum_required(VERSION 3.20)
project(link_probe LANGUAGES CXX)

add_library(link-probe STATIC link-probe.cc hop.cc system-support.cc)
add_library(XOS::LinkProbe ALIAS link-probe)
target_compile_features(link-probe PUBLIC cxx_std_20)
target_include_directories(link-probe PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set_target_properties(link-probe PROPERTIES
    OUTPUT_NAME xos_link_probe CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
target_link_libraries(link-probe PUBLIC Threads::Threads)

if(WIN32)
    target_sources(link-probe PRIVATE async-worker.cc backend/socket.cc backend/windows/icmp.cc)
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
            #include <poll.h>
            int main() {
                sockaddr_in6 address{};
                pollfd descriptor{socket(AF_INET6, SOCK_RAW, IPPROTO_ICMPV6), POLLIN, 0};
                return poll(&descriptor, 1, 0) +
                    inet_pton(AF_INET6, "::1", &address.sin6_addr) +
                    ICMP_TIMXCEED + ICMP6_TIME_EXCEEDED;
            }
        ]=] XOS_LINK_PROBE_HAS_UNIX_ICMP)
        if(XOS_LINK_PROBE_HAS_UNIX_ICMP)
            set(link_probe_platform bsd)
        endif()
    endif()
    if(link_probe_platform)
        target_sources(link-probe PRIVATE async-worker.cc backend/socket.cc backend/posix/icmp.cc
                       backend/posix/packet.cc backend/${link_probe_platform}/icmp-socket.cc)
        target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_NATIVE)
        if(link_probe_platform STREQUAL "linux")
            target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_LINUX_ERROR_QUEUE)
        endif()
    endif()
endif()
