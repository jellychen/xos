local desktop = is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
    "openbsd", "dragonfly", "aix", "solaris", "haiku", "cygwin", "msys")
local webassembly = is_plat("wasm", "wasi") or (is_plat("cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local mobile = is_plat("android", "iphoneos", "appletvos", "applexros", "harmony")

if not desktop and not mobile and not webassembly then
    return
end

target("lanhello_tests")
    set_kind("binary")
    set_default(false)
    add_deps("lanhello")
    if webassembly then
        set_exceptions("no-cxx")
        if is_plat("wasm") then
            set_filename("lanhello_tests.js")
        else
            set_filename("lanhello_tests.wasm")
        end
        add_files("unsupported-tests.cc")
    elseif has_config("lanhello_stub") then
        set_exceptions("cxx")
        add_files("unsupported-tests.cc")
    else
        set_exceptions("cxx")
        add_files("lanhello-tests.cc")
        if is_plat("windows", "mingw") then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "_WIN32_WINNT=0x0602")
        end
    end
    if desktop then
        add_tests("lanhello", {timeout = 10})
    end
target_end()
