local wasi = is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi"))

target("barcode_tests")
    set_kind("binary")
    set_default(false)
    add_deps("barcode")
    add_files("barcode-tests.cc", {cxflags = is_plat("windows") and "/utf-8" or nil})
    if wasi then
        set_exceptions("no-cxx")
        set_filename("barcode_tests.wasm")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys") then
        add_tests("scan", {timeout = 30})
    end
target_end()
