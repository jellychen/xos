local desktop_posix = is_plat("macosx", "linux", "bsd")
local desktop = desktop_posix or is_plat("windows", "mingw")

if desktop or is_plat("android", "harmony", "iphoneos", "appletvos", "watchos", "applexros") then
    target("local_store_tests")
        set_kind("binary")
        set_default(false)
        add_deps("local_store")
        add_files("tests/kv-tests.cc")
        if desktop_posix then
            add_defines("XOS_STORE_TEST_DESKTOP_POSIX")
        end
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        if desktop then
            add_tests("local_store", {timeout = 30})
        end
    target_end()
end
