local use_wasi = get_config("target_os") == "wasi" or (is_plat("wasm", "cross") and
    table.contains(table.wrap(get_config("toolchain")), "wasi"))

target("io_tests")
    set_kind("binary")
    set_default(false)
    add_deps("io")
    add_files("tests/*-tests.cc")
    if use_wasi then
        set_filename("io_tests.wasm")
        add_cxxflags("-fno-exceptions")
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd", "android",
               "solaris", "aix", "haiku", "harmony", "cygwin", "msys") then
        for _, name in ipairs({"io", "buffered", "nonblocking", "text", "files"}) do
            add_tests(name, {group = "io-release", timeout = 30, runargs = {name}})
        end
    end
target_end()
