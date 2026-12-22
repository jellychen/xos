cmake_minimum_required(VERSION 3.20)
project(link-probe VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(XOS_LINK_PROBE_BUILD_TESTS "Build loopback or unsupported backend tests" OFF)
option(XOS_LINK_PROBE_REQUIRE_LOOPBACK "Require IPv4 and IPv6 TCP and ICMP in loopback tests" OFF)
option(XOS_LINK_PROBE_STUB "Build the unsupported backend without native dependencies" OFF)

add_library(link-probe STATIC link-probe.cc hop.cc system-support.cc)
add_library(XOS::LinkProbe ALIAS link-probe)
target_compile_features(link-probe PUBLIC cxx_std_20)
target_compile_options(link-probe PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
target_include_directories(link-probe PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>"
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
set_target_properties(link-probe PROPERTIES
    EXPORT_NAME LinkProbe
    CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)

string(TOLOWER "${CMAKE_SYSTEM_NAME}" link_probe_system)
string(REGEX REPLACE "[ _/-]" "" link_probe_system "${link_probe_system}")
# Carry no native dependencies on systems without a supported event and ICMP ABI.
set(link_probe_backend "")
set(link_probe_check "")
if(NOT XOS_LINK_PROBE_STUB AND NOT WINDOWS_STORE)
    if(link_probe_system MATCHES "^(windows|mingw)$")
        set(link_probe_backend windows)
    elseif(link_probe_system MATCHES "^(linux|android|wearos)$")
        set(link_probe_backend linux)
    elseif(link_probe_system MATCHES
           "^(darwin|macos|macosx|ios|iphoneos|ipados|watchos|tvos|appletvos|visionos|xros|applexros)$")
        set(link_probe_backend darwin)
    elseif(link_probe_system MATCHES "^(bsd|posix|freebsd|netbsd|openbsd|dragonfly|dragonflybsd)$")
        set(link_probe_check bsd)
    elseif(link_probe_system MATCHES "^(ohos|harmony|harmonyos|openharmony|harmonyosopenharmony)$")
        set(link_probe_check linux)
    endif()
endif()

# Cross toolchains may expose only a subset of the system's socket ABI.
if(link_probe_check)
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state(RESET)
    function(link_probe_check_backend)
        set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
        set(CMAKE_CXX_STANDARD 20)
        set(CMAKE_REQUIRED_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/backend/${link_probe_check}")
        check_cxx_source_compiles([=[
            #include "platform-check.cc.in"
        ]=] XOS_LINK_PROBE_HAS_${link_probe_check}_BACKEND)
    endfunction()
    link_probe_check_backend()
    cmake_pop_check_state()
    if(XOS_LINK_PROBE_HAS_${link_probe_check}_BACKEND)
        set(link_probe_backend "${link_probe_check}")
    endif()
endif()

set(link_probe_with_threads OFF)
if(link_probe_backend)
    set(link_probe_with_threads ON)
    target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_NATIVE)
    target_sources(link-probe PRIVATE
        backend/host-resolution.cc backend/native-loop.cc backend/reactor.cc backend/socket.cc)
    if(link_probe_backend STREQUAL "windows")
        target_sources(link-probe PRIVATE backend/windows/icmp.cc)
        target_compile_definitions(link-probe PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
        target_link_libraries(link-probe PUBLIC iphlpapi ws2_32)
    else()
        target_sources(link-probe PRIVATE backend/posix/icmp.cc backend/posix/packet.cc
            backend/${link_probe_backend}/icmp-socket.cc)
        if(link_probe_backend STREQUAL "linux")
            target_compile_definitions(link-probe PRIVATE XOS_LINK_PROBE_LINUX_ERROR_QUEUE XOS_LINK_PROBE_EPOLL)
        endif()
    endif()

    find_package(Threads REQUIRED)
    find_package(c-ares 1.34.9 CONFIG REQUIRED)
    if(TARGET c-ares::cares_static)
        target_link_libraries(link-probe PUBLIC Threads::Threads c-ares::cares_static)
    else()
        target_link_libraries(link-probe PUBLIC Threads::Threads c-ares::cares)
    endif()
elseif(link_probe_system STREQUAL "wasi")
    # The default WASI libc++ runtime does not supply the C++ exception ABI.
    target_compile_options(link-probe PRIVATE -fno-exceptions)
endif()

if(XOS_LINK_PROBE_BUILD_TESTS)
    enable_testing()
    if(link_probe_with_threads)
        add_executable(link_probe_tests ../../benchmark/link-probe/link-probe-tests.cc)
        target_link_libraries(link_probe_tests PRIVATE XOS::LinkProbe)
        if(link_probe_backend STREQUAL "windows")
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
    else()
        add_executable(link_probe_tests ../../benchmark/link-probe/sdk-consumer/main.cc)
        target_compile_definitions(link_probe_tests PRIVATE XOS_LINK_PROBE_EXPECT_UNSUPPORTED)
        target_link_libraries(link_probe_tests PRIVATE XOS::LinkProbe)
        if(link_probe_system STREQUAL "wasi")
            target_compile_options(link_probe_tests PRIVATE -fno-exceptions)
        endif()
        add_test(NAME link_probe_unsupported COMMAND link_probe_tests)
        set_tests_properties(link_probe_unsupported PROPERTIES TIMEOUT 10)
    endif()
    target_compile_options(link_probe_tests PRIVATE "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
endif()

set(link_probe_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSLinkProbe")
configure_package_config_file(cmake/XOSLinkProbeConfig.cmake.in XOSLinkProbeConfig.cmake
    INSTALL_DESTINATION "${link_probe_package_dir}")
write_basic_package_version_file(XOSLinkProbeConfigVersion.cmake
    VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMinorVersion)

install(TARGETS link-probe EXPORT XOSLinkProbeTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES link-probe.h cancellation.h probe-future.h options.h result.h hop.h sample.h
    statistics.h system-support.h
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
