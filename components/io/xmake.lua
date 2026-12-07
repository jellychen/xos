local target_os = get_config("target_os")
local use_wasi = target_os == "wasi" or (is_plat("wasm", "cross") and
    table.contains(table.wrap(get_config("toolchain")), "wasi"))

target("io")
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "components/io"})
    add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    add_files("*.cc")
    if is_plat("linux", "android", "solaris") or
       target_os == "linux" or target_os == "android" or target_os == "solaris" then
        add_defines("_FILE_OFFSET_BITS=64")
    elseif is_plat("aix") or target_os == "aix" then
        add_defines("_LARGE_FILES")
    end
    if is_plat("linux", "bsd", "solaris") or
       target_os == "linux" or target_os == "bsd" or target_os == "freebsd" or
       target_os == "netbsd" or target_os == "openbsd" or target_os == "dragonfly" or
       target_os == "solaris" then
        add_syslinks("pthread", {public = true})
    elseif is_plat("aix") or target_os == "aix" then
        add_syslinks("pthreads", {public = true})
    end
    if use_wasi then
        add_cxxflags("-fno-exceptions")
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()
