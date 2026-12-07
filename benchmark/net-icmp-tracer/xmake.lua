if not is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "openbsd",
               "netbsd", "dragonfly") then
    return
end

target("net_icmp_tracer_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("net-icmp-tracer")
    add_files("tracer-tests.cc")
    if has_config("net_icmp_tracer_stub") then
        add_defines("XOS_ICMP_TRACER_EXPECT_UNSUPPORTED")
    end
    add_tests("net_icmp_tracer", {timeout = 15})
target_end()
