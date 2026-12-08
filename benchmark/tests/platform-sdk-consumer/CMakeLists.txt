cmake_minimum_required(VERSION 3.16)
project(PlatformSdkConsumer LANGUAGES CXX)

set(PLATFORM_SDK_REQUIRED_VERSION "0.1" CACHE STRING "Platform SDK release series")
find_package(NXRPlatform ${PLATFORM_SDK_REQUIRED_VERSION} CONFIG REQUIRED)
add_executable(platform_sdk_consumer main.cc)
target_link_libraries(platform_sdk_consumer PRIVATE NXR::platform_backend)

if(CMAKE_SYSTEM_NAME MATCHES "^(iOS|tvOS|visionOS)$")
    enable_language(OBJCXX)
    target_sources(platform_sdk_consumer PRIVATE apple-main.mm)
    target_compile_definitions(platform_sdk_consumer PRIVATE NXR_PLATFORM_SDK_UIKIT_TEST)
    target_compile_options(platform_sdk_consumer PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    set(platform_sdk_bundle_id org.nxr.platform-sdk-test)
    set(platform_sdk_device_family "1,2")
    set(platform_sdk_device_family_entries "<integer>1</integer><integer>2</integer>")
    if(CMAKE_SYSTEM_NAME STREQUAL "visionOS")
        set(platform_sdk_device_family 7)
        set(platform_sdk_device_family_entries "<integer>7</integer>")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "tvOS")
        set(platform_sdk_device_family 3)
        set(platform_sdk_device_family_entries "<integer>3</integer>")
        target_link_libraries(platform_sdk_consumer PRIVATE "-framework UIKit")
    endif()
    if(CMAKE_SYSTEM_NAME MATCHES "^(tvOS|visionOS)$")
        target_sources(platform_sdk_consumer PRIVATE ../platform-apple-target-tests.cc)
        target_compile_definitions(platform_sdk_consumer PRIVATE NXR_PLATFORM_SDK_APPLE_TARGET_TEST)
    endif()
    if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
        set(platform_sdk_device_family_plist
            "<key>UIDeviceFamily</key><array>${platform_sdk_device_family_entries}</array>")
    endif()
    set_target_properties(platform_sdk_consumer PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_GUI_IDENTIFIER "${platform_sdk_bundle_id}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/apple-info.plist.in"
        XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${platform_sdk_bundle_id}"
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "${platform_sdk_device_family}")
endif()

if(NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR)
    enable_testing()
    add_test(NAME platform_sdk_consumer COMMAND platform_sdk_consumer)
    set_tests_properties(platform_sdk_consumer PROPERTIES TIMEOUT 20)
    if(CMAKE_SYSTEM_NAME STREQUAL "Emscripten")
        add_test(NAME platform_emscripten_directories COMMAND platform_sdk_consumer --guest-directories)
        set_tests_properties(platform_emscripten_directories PROPERTIES TIMEOUT 20)
    endif()
endif()
