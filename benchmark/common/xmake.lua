local common_apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros")
local common_posix_io = common_apple or is_plat("linux", "bsd", "android")
local common_windows = is_plat("windows", "mingw")
local uikit_test_platforms = {iphoneos = "ios", appletvos = "tvos", applexros = "visionos"}
local uikit_test_platform = uikit_test_platforms[get_config("plat")]

if common_posix_io or common_windows or is_plat("harmony") then
    target("common_tests")
        set_kind("binary")
        set_default(false)
        add_deps("common")
        add_files("tests/main.cc", "tests/*/test-*.cc")
        if common_apple then
            add_files("tests/thread/apple/test-run-loop.mm")
        end
        if common_posix_io then
            add_files("tests/thread/posix/test-io-run-loop.cc")
        end
        if common_windows then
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
