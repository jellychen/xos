local platform = XOS_NET_PROXY_TARGET
local system = platform.system
local desktop = system == "macos" or system == "windows" or platform.gsettings or platform.poll

target("net_proxy_tests")
    set_kind("binary")
    set_languages("cxx20")
    if system ~= "wasi" then
        set_exceptions("cxx")
    end
    if system == "wasi" or system == "emscripten" then
        set_extension(system == "wasi" and ".wasm" or ".js")
    end
    set_default(false)
    add_deps("net-proxy")
    add_files("net-proxy-tests.cc")
    if platform.portable then
        add_defines("XOS_NET_PROXY_TEST_PORTABLE")
    elseif platform.descriptor and desktop then
        add_defines("XOS_NET_PROXY_TEST_POSIX")
    end
    if platform.descriptor and not platform.gsettings and system ~= "macos" then
        add_defines("XOS_NET_PROXY_TEST_HOST")
    end
    add_tests("net_proxy", {timeout = 15})
target_end()

if not desktop or is_plat("cross") then
    return
end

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
