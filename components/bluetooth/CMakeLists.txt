cmake_minimum_required(VERSION 3.20)
project(bluetooth LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CheckCXXSourceCompiles)
include(CheckIncludeFileCXX)
include(CMakePushCheckState)

option(XOS_BLUETOOTH_NATIVE "Build the target's native Bluetooth backend" ON)
option(XOS_BLUETOOTH_BLUEZ "Use BlueZ on a target with a reachable BlueZ service" OFF)
option(XOS_BLUETOOTH_BUILD_TESTS "Build the Bluetooth client regression tests" OFF)

set(bluetooth_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_library(bluetooth STATIC
    backend.cc
    bluetooth.cc
    error.cc
    system-support.cc
    backend/session.cc
    backend/uuid.cc)
add_library(XOS::Bluetooth ALIAS bluetooth)
set_target_properties(bluetooth PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_features(bluetooth PUBLIC cxx_std_20)
target_include_directories(bluetooth PUBLIC "${bluetooth_root}")

# WebAssembly SDKs can provide pthread stubs even when no worker can be started.
set(bluetooth_threaded OFF)
if(NOT CMAKE_SYSTEM_NAME MATCHES "^(WASI|Emscripten|Generic)$" AND NOT EMSCRIPTEN)
    find_package(Threads QUIET)
    if(Threads_FOUND)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
        check_cxx_source_compiles([=[
            #include <future>
            #include <thread>
            int main() {
                std::promise<int> result;
                auto future = result.get_future();
                std::thread worker([&] { result.set_value(0); });
                worker.join();
                try { return future.get(); } catch (...) { return 1; }
            }
        ]=] XOS_BLUETOOTH_WORKERS_AVAILABLE)
        cmake_pop_check_state()
        if(XOS_BLUETOOTH_WORKERS_AVAILABLE)
            set(bluetooth_threaded ON)
        endif()
    endif()
endif()

if(bluetooth_threaded)
    target_link_libraries(bluetooth PUBLIC Threads::Threads)
    target_sources(bluetooth PRIVATE backend/host-reply.cc backend/notification-queue.cc
                                        backend/operation-queue.cc)
else()
    target_compile_definitions(bluetooth PUBLIC XOS_BLUETOOTH_NO_THREADS)
    if(CMAKE_SYSTEM_NAME STREQUAL "WASI" AND NOT CMAKE_CXX_FLAGS MATCHES "-fwasm-exceptions")
        target_compile_options(bluetooth PRIVATE -fno-exceptions)
    endif()
endif()

# Select exactly one factory. Missing SDK components leave the portable client available.
set(bluetooth_backend "")
set(bluetooth_status_only OFF)
if(bluetooth_threaded AND XOS_BLUETOOTH_NATIVE)
    if(XOS_BLUETOOTH_BLUEZ OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(BLUETOOTH_GIO QUIET IMPORTED_TARGET gio-2.0)
        endif()
        if(TARGET PkgConfig::BLUETOOTH_GIO)
            set(bluetooth_backend backend/linux/bluez-backend.cc backend/linux/bluez-events.cc)
            target_link_libraries(bluetooth PRIVATE PkgConfig::BLUETOOTH_GIO)
        endif()
    elseif(APPLE)
        find_library(bluetooth_corebluetooth CoreBluetooth)
        find_library(bluetooth_foundation Foundation)
        include(CheckLanguage)
        check_language(OBJCXX)
        if(bluetooth_corebluetooth AND bluetooth_foundation AND CMAKE_OBJCXX_COMPILER)
            enable_language(OBJCXX)
            set_target_properties(bluetooth PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
            set(bluetooth_backend backend/apple/apple-backend.mm)
            target_compile_options(bluetooth PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
            target_link_libraries(bluetooth PRIVATE "${bluetooth_corebluetooth}" "${bluetooth_foundation}")
        endif()
    elseif(WIN32 AND NOT CYGWIN)
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES windowsapp ole32)
        set(bluetooth_winrt_probe [=[
            #include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
            #include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
            #include <winrt/Windows.Devices.Radios.h>
            #include <winrt/Windows.Foundation.Collections.h>
            #include <winrt/Windows.Foundation.Metadata.h>
            #include <winrt/Windows.Storage.Streams.h>
            int main() {
                using namespace winrt::Windows::Devices::Bluetooth;
                BluetoothLEDevice peer{nullptr};
                return peer ? 1 : 0;
            }
        ]=])
        check_cxx_source_compiles("${bluetooth_winrt_probe}" XOS_BLUETOOTH_WINRT_AVAILABLE)
        # Older Windows SDK projections include <experimental/coroutine> in C++20.
        if(NOT XOS_BLUETOOTH_WINRT_AVAILABLE AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
            set(CMAKE_REQUIRED_FLAGS "/await")
            check_cxx_source_compiles("${bluetooth_winrt_probe}" XOS_BLUETOOTH_WINRT_WITH_AWAIT)
            if(XOS_BLUETOOTH_WINRT_WITH_AWAIT)
                set_source_files_properties(backend/windows/windows-backend.cc
                                            PROPERTIES COMPILE_OPTIONS "/await")
                set(XOS_BLUETOOTH_WINRT_AVAILABLE ON)
            endif()
        endif()
        cmake_pop_check_state()
        if(XOS_BLUETOOTH_WINRT_AVAILABLE)
            set(bluetooth_backend backend/windows/windows-backend.cc)
            target_link_libraries(bluetooth PRIVATE windowsapp ole32)
            target_compile_definitions(bluetooth PRIVATE NOMINMAX)
        endif()
    elseif(ANDROID OR CMAKE_SYSTEM_NAME MATCHES "^(Android|WearOS)$")
        check_include_file_cxx("jni.h" XOS_BLUETOOTH_JNI_AVAILABLE)
        if(XOS_BLUETOOTH_JNI_AVAILABLE)
            set(bluetooth_backend backend/android/android-backend.cc)
        endif()
    elseif(CMAKE_SYSTEM_NAME MATCHES "^(OHOS|HarmonyOS|OpenHarmony)$")
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES ace_napi.z)
        check_cxx_source_compiles([=[
            #include <napi/native_api.h>
            int main() {
                auto volatile dispatch = &napi_create_threadsafe_function;
                auto volatile cleanup = &napi_add_env_cleanup_hook;
                return !dispatch || !cleanup;
            }
        ]=] XOS_BLUETOOTH_HARMONY_DISPATCH_AVAILABLE)
        cmake_pop_check_state()
        check_cxx_source_compiles([=[
            #include <ConnectivityKit/bluetooth/oh_bluetooth.h>
            int main() {
                decltype(&OH_Bluetooth_GetBluetoothSwitchState) query = nullptr;
                return query != nullptr;
            }
        ]=] XOS_BLUETOOTH_HARMONY_SWITCH_AVAILABLE)
        if(XOS_BLUETOOTH_HARMONY_DISPATCH_AVAILABLE)
            set(bluetooth_backend backend/harmonyos/harmony-status.cc
                                  backend/harmonyos/harmony-host.cc backend/harmonyos/harmony-backend.cc)
            target_link_libraries(bluetooth PRIVATE ace_napi.z)
            target_compile_definitions(bluetooth PRIVATE XOS_BLUETOOTH_HAS_HARMONY_HOST)
        endif()
        if(XOS_BLUETOOTH_HARMONY_SWITCH_AVAILABLE)
            target_link_libraries(bluetooth PRIVATE ${CMAKE_DL_LIBS})
            target_compile_definitions(bluetooth PRIVATE XOS_BLUETOOTH_HAS_PARTIAL_BACKEND)
            if(NOT bluetooth_backend)
                set(bluetooth_status_only ON)
                set(bluetooth_backend backend/harmonyos/harmony-status.cc)
            endif()
        endif()
    endif()
endif()

if(bluetooth_backend)
    target_sources(bluetooth PRIVATE ${bluetooth_backend})
    if(NOT bluetooth_status_only)
        target_compile_definitions(bluetooth PRIVATE XOS_BLUETOOTH_HAS_NATIVE_BACKEND)
    endif()
else()
    message(STATUS "bluetooth: ${CMAKE_SYSTEM_NAME} default backend is UNSUPPORTED")
    target_sources(bluetooth PRIVATE backend/unsupported.cc)
endif()

if(XOS_BLUETOOTH_BUILD_TESTS)
    enable_testing()
    add_subdirectory("${bluetooth_root}/benchmark/bluetooth" benchmark)
endif()
