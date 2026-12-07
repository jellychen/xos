if is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
    target("link_probe_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("link-probe")
        add_files("link-probe-tests.cc")
        if is_plat("windows", "mingw") then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        end
        add_tests("link_probe", {timeout = 15})
    target_end()
end
