cmake_minimum_required(VERSION 3.20)
project(XOSIpc VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(XOS_IPC_STUB "Build IPC with the unsupported backend" OFF)
add_library(ipc STATIC channel.cc listener.cc system-support.cc)
add_library(XOS::Ipc ALIAS ipc)
set_target_properties(ipc PROPERTIES OUTPUT_NAME xos_ipc EXPORT_NAME Ipc)
target_compile_features(ipc PUBLIC cxx_std_20)
if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    target_compile_options(ipc PUBLIC -fno-exceptions)
endif()
target_include_directories(ipc PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

if(XOS_IPC_STUB)
    target_sources(ipc PRIVATE backend/unsupported.cc)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows" AND NOT WINDOWS_STORE)
    target_sources(ipc PRIVATE backend/windows.cc)
    target_compile_definitions(ipc PRIVATE XOS_IPC_NATIVE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(ipc PRIVATE advapi32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(ipc PRIVATE backend/posix.cc)
    target_compile_definitions(ipc PRIVATE XOS_IPC_NATIVE)
else()
    target_sources(ipc PRIVATE backend/unsupported.cc)
endif()

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSIpc")
install(TARGETS ipc EXPORT XOSIpcTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES ipc.h channel.h endpoint.h listener.h result.h system-support.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/ipc")
install(FILES ../../common/time/deadline.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/time")
install(FILES ../../common/types/result.h ../../common/types/system-support.h DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/types")
install(FILES README.md DESTINATION "${CMAKE_INSTALL_DATADIR}/xos/ipc")
install(EXPORT XOSIpcTargets NAMESPACE XOS:: FILE XOSIpcConfig.cmake DESTINATION "${package_dir}")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/XOSIpcConfigVersion.cmake" DESTINATION "${package_dir}")
