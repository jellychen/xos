local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("subscriber_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("subscriber")
    add_files(has_config("subscriber_has_runtime") and "event-bus-tests.cc" or "unsupported-tests.cc")
    if wasi then
        set_filename("subscriber_tests.wasm")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys") then
        add_tests("subscriber", {timeout = 30})
    end
target_end()

if not has_config("subscriber_has_runtime") then
    return
end

target("subscriber_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("subscriber")
    add_files("event-bus-bench.cc")
    if wasi then
        set_filename("subscriber_bench.wasm")
    end
target_end()
