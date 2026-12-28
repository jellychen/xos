local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("me")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system of a cross target")
    option_end()
end

local aliases = {
    macosx = "macos", iphoneos = "ios", appletvos = "tvos", applexros = "visionos",
    mingw = "windows", msys = "cygwin", sunos = "solaris", dragonflybsd = "dragonfly",
    harmony = "harmonyos", ohos = "harmonyos", openharmony = "harmonyos",
    harmonyosopenharmony = "harmonyos"
}
local platform = get_config("plat") or os.host()
local requested = (get_config("target_os") or ""):lower():gsub("[%s_/%-]", "")
if (platform == "cross" or platform == "wasm") and
    (requested == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")) then
    platform = "wasi"
elseif platform == "wasm" then
    platform = "emscripten"
elseif platform == "cross" or (platform == "bsd" and requested ~= "") or
    (platform == "iphoneos" and requested == "ipados") or
    (platform == "android" and requested == "wearos") then
    platform = requested
end
platform = aliases[platform] or platform
local systems = {
    "macos", "ios", "ipados", "tvos", "watchos", "visionos", "windows", "linux", "android",
    "wearos", "harmonyos", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "cygwin",
    "solaris", "aix", "haiku", "wasi", "emscripten"
}
if not table.contains(systems, platform) then
    platform = "generic"
end

target("me")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(me.h)", "(cpu-sample.h)", "(resource-limit.h)", "(resource-usage.h)",
        "(restrictions.h)", {prefixdir = "components/me"})
    add_files("me.cc")
    before_build(function (target)
        -- The root source can finish before a platform source creates the dependency directory.
        os.mkdir(target:dependir())
    end)
target_end()

XOS_ME_PLATFORM = platform
includes("platform/" .. platform .. "/xmake.lua")
if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/me/xmake.lua")) then
    includes("../../benchmark/me/xmake.lua")
end
