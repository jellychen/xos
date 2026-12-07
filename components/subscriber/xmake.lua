local wasi = is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi"))
local pthread_platforms = {"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "aix", "solaris", "cygwin", "msys"}

target("subscriber")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/subscriber"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(event-bus.h)", "(listener.h)", "(subscription.h)", "(typed-listener.h)",
        {prefixdir = "components/subscriber"})
    add_files("event-bus.cc", "subscription.cc")
    if is_plat(table.unpack(pthread_platforms)) or
       (is_plat("cross") and table.contains(pthread_platforms, get_config("target_os"))) then
        add_syslinks("pthread", {public = true})
    end
    if is_plat("wasm") and not wasi then
        add_ldflags("-fexceptions", {public = true, force = true})
    end
target_end()
