local wasi = is_plat("wasi") or (is_plat("cross", "wasm") and
    ((get_config("target_os") or ""):lower() == "wasi" or
     table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("memberlist_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("memberlist")
    add_files("memberlist-tests.cc")
    add_tests("memberlist", {timeout = 20})
target_end()

target("memberlist_interop_peer")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("memberlist")
    add_files("interop-peer.cc")
target_end()

target("memberlist_latency")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("memberlist")
    add_files("latency.cc")
target_end()
