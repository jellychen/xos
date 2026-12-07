if is_plat("macosx", "linux", "windows", "mingw") then
    target("zlib_tests")
        set_kind("binary")
        set_default(false)
        add_deps("zlib")
        add_files("tests/zlib-tests.cc")
        add_tests("zlib", {timeout = 30})
    target_end()
end
