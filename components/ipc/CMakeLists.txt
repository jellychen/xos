cmake_minimum_required(VERSION 3.20)
project(XOSIpc VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(XOS_IPC_STUB "Build IPC with the unsupported backend" OFF)
add_library(ipc STATIC async-request.cc channel.cc listener.cc system-support.cc text-server.cc
    backend/posix.cc backend/windows.cc backend/unsupported.cc)
add_library(XOS::Ipc ALIAS ipc)
set_target_properties(ipc PROPERTIES OUTPUT_NAME xos_ipc EXPORT_NAME Ipc)
target_compile_features(ipc PUBLIC cxx_std_20)
if(UNIX AND NOT CMAKE_SYSTEM_NAME MATCHES "^(WASI|Emscripten)$")
    set_property(TARGET ipc PROPERTY POSITION_INDEPENDENT_CODE ON)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    target_compile_options(ipc PUBLIC -fno-exceptions)
endif()
if(MSVC)
    target_compile_options(ipc PRIVATE /EHsc)
endif()
target_include_directories(ipc PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

if(XOS_IPC_STUB OR WINDOWS_STORE)
    target_compile_definitions(ipc PRIVATE XOS_IPC_FORCE_UNSUPPORTED)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    target_compile_definitions(ipc PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(ipc PRIVATE advapi32)
elseif(CMAKE_SYSTEM_NAME MATCHES "^(SunOS|Solaris|illumos)$")
    include(CheckCXXSymbolExists)
    check_cxx_symbol_exists(flock "sys/file.h" XOS_IPC_SUNOS_FLOCK)
    check_cxx_symbol_exists(getpeerucred "ucred.h" XOS_IPC_SUNOS_PEERCRED)
    if(XOS_IPC_SUNOS_FLOCK AND XOS_IPC_SUNOS_PEERCRED)
        target_compile_definitions(ipc PRIVATE XOS_IPC_SUNOS_NATIVE)
        target_link_libraries(ipc PRIVATE socket)
    endif()
endif()

set(XOS_IPC_NEEDS_THREADS OFF)
if(NOT XOS_IPC_STUB AND NOT CMAKE_SYSTEM_NAME MATCHES "^(WASI|Emscripten)$")
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads QUIET)
    if(Threads_FOUND)
        target_link_libraries(ipc PRIVATE Threads::Threads)
        set(XOS_IPC_NEEDS_THREADS ON)
    endif()
endif()

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSIpc")
set(sdk_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    set(sdk_arch "${CMAKE_OSX_ARCHITECTURES}")
elseif(CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(sdk_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
endif()
set(sdk_flavor auto)
if(XOS_IPC_STUB OR WINDOWS_STORE)
    set(sdk_flavor stub)
endif()
set(sdk_compiler_target "${CMAKE_CXX_COMPILER_TARGET}")
if(NOT sdk_compiler_target AND NOT MSVC AND CMAKE_SYSTEM_NAME MATCHES "^(Linux|Windows)$")
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine
        RESULT_VARIABLE sdk_target_status OUTPUT_VARIABLE sdk_target_output
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(sdk_target_status STREQUAL "0" AND sdk_target_output MATCHES "^[a-zA-Z0-9_.+-]+$")
        set(sdk_compiler_target "${sdk_target_output}")
    endif()
endif()
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/xos-ipc-sdk-$<CONFIG>.txt" CONTENT
"version=${PROJECT_VERSION}
system=${CMAKE_SYSTEM_NAME}
architecture=${sdk_arch}
compiler=${CMAKE_CXX_COMPILER_ID}
compiler_version=${CMAKE_CXX_COMPILER_VERSION}
compiler_target=${sdk_compiler_target}
configuration=$<CONFIG>
flavor=${sdk_flavor}
")
install(TARGETS ipc EXPORT XOSIpcTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES ipc.h async-request.h channel.h endpoint.h listener.h result.h system-support.h text-server.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ipc")
install(FILES ../../common/time/deadline.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/time")
install(FILES ../../common/types/result.h ../../common/types/system-support.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/types")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/xos/ipc")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/xos-ipc-sdk-$<CONFIG>.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/xos/ipc" RENAME sdk.txt)
install(EXPORT XOSIpcTargets NAMESPACE XOS:: FILE XOSIpcTargets.cmake DESTINATION "${package_dir}")
configure_package_config_file(
    XOSIpcConfig.cmake.in "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfig.cmake"
    INSTALL_DESTINATION "${package_dir}"
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfigVersion.cmake" DESTINATION "${package_dir}")
