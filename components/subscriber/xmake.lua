local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_subscriber")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the OS of a cross target")
    option_end()
end

local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local pthread_platforms = {"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "dragonflybsd", "aix", "solaris", "sunos", "illumos", "cygwin", "msys"}
local pthread = is_plat(table.unpack(pthread_platforms)) or
    (is_plat("cross") and table.contains(pthread_platforms, get_config("target_os")))

option("subscriber_has_runtime")
    set_showmenu(false)
    set_languages("cxx20")
    add_includedirs(path.join(os.scriptdir(), "../.."))
    if pthread then
        add_syslinks("pthread")
    end
    on_check(function (option)
        import("lib.detect.check_cxxsnippets")
        local source = io.readfile(path.join(os.scriptdir(), "runtime-check.cc.in"))
        local available = check_cxxsnippets(source, {target = option})
        option:enable(available)
    end)
option_end()

target("subscriber")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/subscriber"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(event-bus.h)", "(listener.h)", "(subscription.h)", "(typed-listener.h)",
        "(synchronization.h)",
        {prefixdir = "components/subscriber"})
    if has_config("subscriber_has_runtime") then
        add_files("event-bus.cc", "subscription.cc")
        if pthread then
            add_syslinks("pthread", {public = true})
        end
    else
        add_files("unsupported.cc")
        add_defines("XOS_SUBSCRIBER_UNSUPPORTED", {public = true})
    end
    if not wasi and (is_plat("wasm", "emscripten") or get_config("target_os") == "emscripten") then
        add_ldflags("-fexceptions", {public = true, force = true})
    end
target_end()

if standalone then
    includes("../../benchmark/subscriber/xmake.lua")
end
