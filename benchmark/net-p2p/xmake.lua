local wasi = is_plat("wasi") or (is_plat("cross", "wasm") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("net_p2p_platform_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("net_p2p")
    add_files("platform-tests.cc")
    add_tests("platform", {timeout = 10})
target_end()

local desktop = is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly")
if desktop or is_plat("android", "iphoneos", "appletvos", "watchos", "xros") then
    target("net_p2p_tests")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("net_p2p")
        add_files("direct-tests.cc")
        if desktop then
            add_tests("direct", {timeout = 30})
        end
    target_end()
    target("net_p2p_wait_benchmark")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("net_p2p")
        add_files("wait-benchmark.cc")
    target_end()
end
