local wasi = is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi"))

target("val_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("val")
    add_files("value-tests.cc", "value-stress.cc", "codec-tests.cc")
    if wasi then
        set_filename("val_tests.wasm")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys") then
        add_tests("value", {timeout = 30})
    end
    if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
               "aix", "solaris", "cygwin", "msys") then
        add_syslinks("pthread")
    end
target_end()

target("val_bench")
    set_kind("binary")
    set_default(false)
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_deps("val")
    add_files("value-bench.cc")
    if wasi then
        set_filename("val_bench.wasm")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys") then
        add_tests("performance", {timeout = 30, group = "benchmark"})
    end
target_end()
