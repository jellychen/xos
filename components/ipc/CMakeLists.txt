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

include(CheckCXXSourceCompiles)
include(CMakePushCheckState)
string(TOLOWER "${CMAKE_SYSTEM_NAME}" ipc_system)
string(REGEX REPLACE "[ _/-]" "" ipc_system "${ipc_system}")
set(ipc_native_targets windows darwin macos linux android wearos ios ipados watchos tvos visionos
    harmony ohos harmonyos openharmony harmonyosopenharmony freebsd netbsd openbsd dragonfly dragonflybsd)
set(ipc_optional_targets bsd sunos solaris illumos aix haiku cygwin msys)

# Unknown systems, Generic, WASI and Emscripten must not inherit the build host's backend.
set(sdk_flavor stub)
set(XOS_IPC_NEEDS_THREADS OFF)
if(NOT XOS_IPC_STUB AND NOT WINDOWS_STORE AND
   (ipc_system IN_LIST ipc_native_targets OR ipc_system IN_LIST ipc_optional_targets))
    cmake_push_check_state(RESET)
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads QUIET)
    if(Threads_FOUND)
        list(APPEND CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    if(ipc_system IN_LIST ipc_optional_targets)
        if(ipc_system MATCHES "^(sunos|solaris|illumos)$")
            list(APPEND CMAKE_REQUIRED_LIBRARIES socket)
        elseif(ipc_system STREQUAL "haiku")
            list(APPEND CMAKE_REQUIRED_LIBRARIES network)
        endif()
        # A compile-only probe cannot tell whether peer credential functions are linkable.
        function(ipc_check_posix)
            set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
            set(CMAKE_CXX_STANDARD 20)
            set(CMAKE_REQUIRED_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/backend")
            check_cxx_source_compiles("#include \"posix-check.cc.in\"" XOS_IPC_HAS_POSIX_EXTENSIONS)
        endfunction()
        ipc_check_posix()
        if(XOS_IPC_HAS_POSIX_EXTENSIONS)
            target_compile_definitions(ipc PRIVATE XOS_IPC_PROBED_POSIX)
            set(sdk_flavor native)
        endif()
    else()
        # Check the target compiler as well as the toolchain's system name.
        set(CMAKE_REQUIRED_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}")
        if(MSVC)
            set(CMAKE_REQUIRED_FLAGS "/EHsc")
        endif()
        check_cxx_source_compiles([[
            #include "backend/target.h"
            #if !defined(XOS_IPC_BACKEND_POSIX) && !defined(XOS_IPC_BACKEND_WINDOWS)
            #error No native IPC backend
            #endif
            int main() { return 0; }
        ]] XOS_IPC_HAS_NATIVE_BACKEND)
        if(XOS_IPC_HAS_NATIVE_BACKEND)
            set(sdk_flavor native)
            if(ipc_system STREQUAL "windows")
                target_compile_definitions(ipc PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
                list(APPEND CMAKE_REQUIRED_LIBRARIES advapi32)
            endif()
        endif()
    endif()
    if(sdk_flavor STREQUAL "native")
        target_link_libraries(ipc PRIVATE ${CMAKE_REQUIRED_LIBRARIES})
        if(Threads_FOUND)
            set(XOS_IPC_NEEDS_THREADS ON)
        endif()
    endif()
    cmake_pop_check_state()
endif()
if(sdk_flavor STREQUAL "stub")
    target_compile_definitions(ipc PRIVATE XOS_IPC_FORCE_UNSUPPORTED)
endif()
message(STATUS "IPC backend for ${CMAKE_SYSTEM_NAME}: ${sdk_flavor}")

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSIpc")
set(sdk_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(APPLE AND CMAKE_OSX_ARCHITECTURES)
    set(sdk_arch "${CMAKE_OSX_ARCHITECTURES}")
elseif(CMAKE_CXX_COMPILER_ARCHITECTURE_ID)
    set(sdk_arch "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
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
