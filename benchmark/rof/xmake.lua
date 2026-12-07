target("rof_tests")
    set_kind("binary")
    set_default(false)
    add_deps("rof")
    add_files("tests/rof-tests.cc")
    if is_plat("iphoneos", "appletvos", "applexros") then
        add_rules("xcode.application")
        set_values("xcode.bundle_identifier", "io.xos.rof-tests")
        add_defines("XOS_ROF_TEST_UIKIT_APP")
        add_mxflags("-fobjc-arc")
        add_files("tests/apple/main.mm", "tests/apple/Info.plist")
    else
        add_tests("rof", {group = "rof", timeout = 30})
    end
target_end()

if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    target("rof_cli_test")
        set_kind("phony")
        set_default(false)
        add_deps("rof-pack")
        add_tests("cli", {group = "rof"})
        on_test(function (target)
            local python = is_host("windows") and "python" or "python3"
            return os.execv(python, {path.join(target:scriptdir(), "tests", "rof-cli-test.py"),
                                     path.absolute(target:dep("rof-pack"):targetfile())}) == 0
        end)
    target_end()
end
