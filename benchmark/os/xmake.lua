if is_plat("macosx", "windows", "mingw", "linux", "bsd") then
    if is_plat("windows") then
        add_cxxflags("/utf-8", {tools = "cl"})
    end
    target("os_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("os")
        add_files("os-tests.cc")
        add_tests("os", {timeout = 20})
    target_end()
    target("os_inspection_tests")
        set_kind("binary")
        set_languages("cxx20")
        set_default(false)
        add_deps("os")
        if is_plat("windows", "mingw") then
            add_syslinks("ws2_32")
        end
        add_files("inspection-tests.cc")
        add_tests("inspection", {timeout = 25})
    target_end()
end
