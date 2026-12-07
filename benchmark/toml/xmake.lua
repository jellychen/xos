if is_plat("macosx", "linux", "windows", "mingw") then
    target("toml_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("toml")
        add_files("toml-tests.cc")
        add_tests("toml")
    target_end()
end
