cmake_minimum_required(VERSION 3.21)
project(XOSSubscriber VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

if(PROJECT_IS_TOP_LEVEL)
    include(CTest)
endif()

set(subscriber_exceptions_default ON)
if(CMAKE_SYSTEM_NAME STREQUAL "WASI")
    set(subscriber_exceptions_default OFF)
endif()

option(XOS_SUBSCRIBER_EXCEPTIONS "Enable C++ exception propagation"
       ${subscriber_exceptions_default})
option(XOS_SUBSCRIBER_BUILD_BENCHMARK "Build the subscriber performance benchmark" OFF)

add_library(subscriber STATIC system-support.cc)
add_library(XOS::Subscriber ALIAS subscriber)
set_target_properties(subscriber PROPERTIES
    EXPORT_NAME Subscriber
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON)
target_compile_features(subscriber PUBLIC cxx_std_20)
target_include_directories(subscriber PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../..>"
    "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

# A cross target may provide synchronization in its C++ runtime without a pthread package.
include(CheckCXXSourceCompiles)
function(subscriber_check_runtime)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_REQUIRED_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    if(subscriber_needs_threads)
        set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    endif()
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/runtime-check.cc.in" probe)
    unset(XOS_SUBSCRIBER_HAS_RUNTIME CACHE)
    check_cxx_source_compiles("${probe}" XOS_SUBSCRIBER_HAS_RUNTIME)
endfunction()

set(subscriber_needs_threads OFF)
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(WASI|Emscripten|Generic)$")
    set(THREADS_PREFER_PTHREAD_FLAG ON)
    find_package(Threads QUIET)
    if(Threads_FOUND)
        set(subscriber_needs_threads ON)
    endif()
endif()

subscriber_check_runtime()
if(XOS_SUBSCRIBER_HAS_RUNTIME)
    target_sources(subscriber PRIVATE event-bus.cc subscription.cc)
    if(subscriber_needs_threads)
        target_link_libraries(subscriber PUBLIC Threads::Threads)
    endif()
else()
    message(STATUS "Subscriber: UNSUPPORTED on this target, building inactive event bus")
    set(subscriber_needs_threads OFF)
    target_sources(subscriber PRIVATE unsupported.cc)
    target_compile_definitions(subscriber PUBLIC XOS_SUBSCRIBER_UNSUPPORTED)
endif()

function(subscriber_configure_exceptions target)
    if(MSVC)
        if(XOS_SUBSCRIBER_EXCEPTIONS)
            target_compile_options(${target} PRIVATE /EHsc)
        else()
            target_compile_options(${target} PRIVATE /EHs-c-)
        endif()
    elseif(XOS_SUBSCRIBER_EXCEPTIONS)
        target_compile_options(${target} PRIVATE -fexceptions)
    else()
        target_compile_options(${target} PRIVATE -fno-exceptions)
    endif()
endfunction()

subscriber_configure_exceptions(subscriber)
if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten" AND XOS_SUBSCRIBER_EXCEPTIONS)
    target_link_options(subscriber INTERFACE -fexceptions)
endif()

set(subscriber_benchmark_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../benchmark/subscriber")
if(BUILD_TESTING)
    if(XOS_SUBSCRIBER_HAS_RUNTIME)
        add_executable(subscriber_tests "${subscriber_benchmark_dir}/event-bus-tests.cc")
    else()
        add_executable(subscriber_tests "${subscriber_benchmark_dir}/unsupported-tests.cc")
    endif()
    target_link_libraries(subscriber_tests PRIVATE XOS::Subscriber)
    subscriber_configure_exceptions(subscriber_tests)
    if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
        add_test(NAME subscriber COMMAND subscriber_tests)
        set_tests_properties(subscriber PROPERTIES TIMEOUT 30)
    endif()
endif()

if(XOS_SUBSCRIBER_BUILD_BENCHMARK AND XOS_SUBSCRIBER_HAS_RUNTIME)
    add_executable(subscriber_bench "${subscriber_benchmark_dir}/event-bus-bench.cc")
    target_link_libraries(subscriber_bench PRIVATE XOS::Subscriber)
    subscriber_configure_exceptions(subscriber_bench)
endif()

set(subscriber_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/XOSSubscriber")
configure_package_config_file(cmake/XOSSubscriberConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/XOSSubscriberConfig.cmake"
    INSTALL_DESTINATION "${subscriber_package_dir}")
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/XOSSubscriberConfigVersion.cmake"
    COMPATIBILITY SameMinorVersion)

install(TARGETS subscriber EXPORT XOSSubscriberTargets ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(FILES event-bus.h listener.h subscription.h typed-listener.h system-support.h synchronization.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/components/subscriber")
install(FILES ../../common/types/system-support.h
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/common/types")
install(EXPORT XOSSubscriberTargets NAMESPACE XOS:: DESTINATION "${subscriber_package_dir}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/XOSSubscriberConfig.cmake"
              "${CMAKE_CURRENT_BINARY_DIR}/XOSSubscriberConfigVersion.cmake"
    DESTINATION "${subscriber_package_dir}")
