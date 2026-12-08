if not is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "openbsd",
               "netbsd", "dragonfly") then
    return
end

target("net_proxy_tests")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    set_default(false)
    add_deps("net-proxy")
    add_files("net-proxy-tests.cc")
    if is_plat("macosx", "linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
        add_defines("XOS_NET_PROXY_TEST_POSIX")
    end
    add_tests("net_proxy", {timeout = 15})
target_end()

target("net_proxy_packet_bench")
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    set_default(false)
    add_deps("net-proxy")
    add_files("packet-bench.cc")
    if is_plat("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
        add_syslinks("pthread")
    end
target_end()

if is_plat("linux") then
    target("net_proxy_linux_packet_bench")
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        set_default(false)
        add_deps("net-proxy")
        add_files("linux-packet-bench.cc")
    target_end()

    target("net_proxy_linux_smoke")
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        set_default(false)
        add_deps("net-proxy")
        add_files("linux-tun-smoke.cc", "udp-probe.cc")
    target_end()

    target("net_proxy_linux_tun_bench")
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        set_default(false)
        add_deps("net-proxy")
        add_files("linux-tun-bench.cc")
    target_end()
end

if is_plat("windows", "mingw") then
    target("net_proxy_windows_smoke")
        set_kind("binary")
        set_languages("cxx20")
        set_exceptions("cxx")
        set_default(false)
        add_deps("net-proxy")
        add_files("windows-smoke.cc", "udp-probe.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        if is_plat("mingw") then
            add_ldflags("-municode", {force = true})
        end
    target_end()
end
