if is_plat("macosx", "windows", "mingw", "linux", "bsd", "freebsd", "netbsd", "openbsd") then
    target("location_tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("location")
        add_files("location-tests.cc")
        add_tests("location", {timeout = 20})
    target_end()
end
