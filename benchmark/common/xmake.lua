local platform = XOS_COMMON_PLATFORM
if platform.portable then
    target("common_tests")
        set_kind("binary")
        set_default(false)
        add_deps("common")
        add_files("tests/portable-main.cc")
        if platform.system == "emscripten" then
            set_filename("common_tests.js")
        elseif platform.system == "wasi" then
            set_filename("common_tests.wasm")
        end
        add_tests("common")
    target_end()
    return
end

local uikit_test_platforms = {iphoneos = "ios", appletvos = "tvos", applexros = "visionos"}
local uikit_test_platform = uikit_test_platforms[get_config("plat")]

if is_plat("macosx") then
    target("common_test_native_failures")
        set_kind("shared")
        set_default(false)
        set_languages("c11")
        add_files("tests/apple/native-failure-shim.c")
        add_frameworks("CoreFoundation")
    target_end()
end

if platform.posix or platform.windows then
    target("common_tests")
        set_kind("binary")
        set_default(false)
        add_deps("common")
        add_files("tests/main.cc", "tests/*/test-*.cc")
        add_files("../timer/timer-tests.cc", {defines = "COMMON_TEST_EMBED_TIMER_SUITE"})
        if platform.apple then
            add_files("tests/thread/apple/test-run-loop.mm")
        end
        if is_plat("macosx") then
            add_deps("common_test_native_failures")
            add_defines("COMMON_TEST_MAC_NATIVE_FAILURES")
            add_files("tests/apple/native-failure-tests.cc")
        end
        if platform.posix then
            add_files("tests/thread/posix/test-io-run-loop.cc")
        end
        if platform.system == "android" then
            add_files("tests/thread/android/test-event-looper.cc")
        end
        if platform.windows then
            add_files("tests/thread/windows/test-run-loop.cc", "tests/thread/windows/test-io-run-loop.cc",
                "tests/thread/windows/test-job-notification.cc")
            add_syslinks("shell32")
        end
        if uikit_test_platform then
            add_rules("xcode.application")
            set_values("xcode.bundle_identifier", "io.nxr.common-tests")
            add_defines("COMMON_TEST_UIKIT_APP")
            add_mxflags("-fobjc-arc")
            add_files("tests/apple/main.mm", "tests/" .. uikit_test_platform .. "/Info.plist")
        else
            add_tests("common")
        end
    target_end()
end

if is_plat("android") then
    target("event_looper_android_host_tests")
        set_kind("shared")
        set_default(false)
        set_runtimes("c++_shared")
        add_deps("common")
        add_files("tests/thread/android/host-probe.cc")
        add_syslinks("log")
    target_end()
elseif is_plat("harmony") then
    target("event_looper_harmony_host_tests")
        set_kind("shared")
        set_default(false)
        add_deps("common")
        add_files("tests/thread/harmony/host-probe.cc")
    target_end()
end

if is_plat("macosx", "windows", "mingw", "linux") then
    target("event_looper_window_tests")
        set_kind("binary")
        set_default(false)
        add_deps("common")
        if is_plat("macosx") then
            add_files("tests/thread/apple/test-window-tracking.mm")
            add_frameworks("AppKit")
            add_mxflags("-fobjc-arc")
        elseif is_plat("windows", "mingw") then
            add_files("tests/thread/windows/test-window-tracking.cc")
            add_defines("NOMINMAX", "UNICODE", "_UNICODE")
        else
            add_files("tests/thread/linux/test-window-tracking.cc")
            add_syslinks("X11")
        end
    target_end()
end
