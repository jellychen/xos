if is_plat("macosx", "linux", "windows", "mingw") then
    target("ini_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("ini")
        add_files("ini-tests.cc")
        add_tests("ini")
    target_end()
end
