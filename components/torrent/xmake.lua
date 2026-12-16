if os.projectdir() == os.scriptdir() then
    set_project("torrent")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local links = {}
if platform.windows then
    links = {"ws2_32"}
elseif platform.system == "solaris" then
    links = {"pthread", "socket", "nsl"}
elseif platform.system == "haiku" then
    links = {"network"}
elseif platform.pthread or platform.system == "cygwin" then
    links = {"pthread"}
end

-- Probe the target SDK without running target binaries on the build host.
local candidate = not platform.portable and platform.system ~= "watchos"
if candidate then
    option("torrent_has_native")
        set_showmenu(false)
        set_languages("cxx20")
        add_includedirs(os.scriptdir())
        if platform.windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_cxxflags("/EHsc", {tools = "cl"})
        elseif platform.system == "haiku" then
            add_defines("_DEFAULT_SOURCE")
        end
        for _, link in ipairs(links) do
            add_syslinks(link)
        end
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(path.join(os.scriptdir(), "native-check.cc.in"))
            option:enable(check_cxxsnippets(source, {target = option}))
        end)
    option_end()
end
XOS_TORRENT_NATIVE = candidate and has_config("torrent_has_native")
XOS_TORRENT_WASM = platform.system == "wasi" or platform.system == "emscripten"

target("torrent")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(torrent.h)", "(client.h)", "(peer.h)", "(progress.h)",
                    "(settings.h)", "(source.h)", "(system-support.h)", "(transfer.h)",
                    {prefixdir = "torrent"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    if XOS_TORRENT_NATIVE then
        set_exceptions("cxx")
        add_defines("XOS_TORRENT_NATIVE")
        add_files("*.cc")
        if platform.windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        elseif platform.system == "haiku" then
            add_defines("_DEFAULT_SOURCE")
        elseif is_plat("android") then
            set_runtimes("c++_shared")
        end
        for _, link in ipairs(links) do
            add_syslinks(link, {public = true})
        end
    else
        add_files("source.cc", "system-support.cc", "portable/unsupported.cc")
        if XOS_TORRENT_WASM then
            set_exceptions("no-cxx")
        end
    end
target_end()
