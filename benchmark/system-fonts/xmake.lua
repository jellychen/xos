if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    target("system-fonts-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_deps("system-fonts")
        add_files("system-fonts-tests.cc")
        if is_plat("linux", "bsd", "mingw") then
            add_syslinks("pthread")
        end
        add_tests("native")
    target_end()

    target("system-fonts-reader-tests")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_files("reader-tests.cc", "../../components/system-fonts/*.cc",
            "../../components/system-fonts/platform/files.cc")
        add_tests("collection")
    target_end()
end
