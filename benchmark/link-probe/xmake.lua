local backend = XOS_LINK_PROBE_BUILD.backend
if not backend or is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "openbsd",
    "netbsd", "dragonfly", "dragonflybsd") then
    target("link_probe_tests")
        set_kind("binary")
        set_languages("cxx20")
        add_cxxflags("/utf-8", {tools = "cl"})
        set_default(false)
        set_exceptions(XOS_LINK_PROBE_BUILD.platform.system == "wasi" and "no-cxx" or "cxx")
        add_deps("link-probe")
        if backend then
            add_files("link-probe-tests.cc")
        else
            add_files("sdk-consumer/main.cc")
            add_defines("XOS_LINK_PROBE_EXPECT_UNSUPPORTED")
        end
        if backend == "windows" then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        end
        add_tests("link_probe", {timeout = 15})
    target_end()
end
