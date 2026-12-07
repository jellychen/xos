if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("os_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("os")
        add_files("os-tests.cc")
        add_tests("os", {timeout = 20})
    target_end()
end
