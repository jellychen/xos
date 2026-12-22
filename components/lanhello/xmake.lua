local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("lanhello")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("lanhello_stub")
        set_default(false)
        set_showmenu(true)
        set_description("Build without native discovery")
    option_end()
end

-- Resolve cross builds from the target OS, including Wear OS, iPadOS and OpenHarmony aliases.
includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
includes("targets.lua")
local build = xos_lanhello_target(platform, has_config("lanhello_stub"), has_config("lanhello_has_posix"))
XOS_LANHELLO_BUILD = build

-- Compile and link with the target SDK. Never execute the probe on the build host.
if build.probe then
    option("lanhello_has_posix")
        set_showmenu(false)
        set_languages("cxx20")
        add_includedirs(os.scriptdir())
        if platform.system == "haiku" then
            add_defines("_DEFAULT_SOURCE")
        end
        add_syslinks(table.unpack(build.links))
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(path.join(os.scriptdir(), "posix-check.cc.in"))
            option:enable(check_cxxsnippets(source, {target = option}))
        end)
    option_end()
end

target("lanhello")
    set_kind("static")
    set_languages("cxx20")
    add_cxxflags("/utf-8", {tools = "cl"})
    set_exceptions(build.portable and "no-cxx" or "cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_headerfiles("(api-config.h)", "(cancellation.h)", "(device.h)", "(discovery.h)",
        "(lanhello.h)", "(scan-result.h)", "(scan-task.h)", "(system-support.h)",
        {prefixdir = "lanhello"})
    add_files("cancellation.cc", "discovery.cc", "scan-dispatch.cc", "scan-task.cc", "system-support.cc")

    if build.native then
        if not standalone and not has_config("lanhello_only") and XOS_COMPONENTS and
            XOS_COMPONENTS.common and get_config("common") ~= false then
            add_deps("common")
        else
            -- Standalone builds need only these Common implementations.
            add_files("../../common/numerics/secure-random.cc", "../../common/strings/utf8.cc",
                "../../common/uuid/uuid.cc")
        end
        add_defines("XOS_LANHELLO_NATIVE")
        add_files("browse-cache.cc", "dns-wire.cc", "interface.cc", "io-wakeup.cc", "lanhello.cc",
            "publication.cc", "scan-reactor.cc", "transport.cc")
        for _, link in ipairs(build.links) do
            add_syslinks(link, {public = true})
        end
        if platform.windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        elseif platform.system == "haiku" then
            -- Haiku exposes getifaddrs through its BSD compatibility headers.
            add_defines("_DEFAULT_SOURCE")
        elseif is_plat("android") then
            set_runtimes("c++_shared")
        end
    elseif build.portable then
        add_defines("XOS_LANHELLO_PORTABLE_ONLY", {public = true})
    else
        add_files("unsupported.cc")
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/lanhello/xmake.lua")) then
    includes("../../benchmark/lanhello/xmake.lua")
end
