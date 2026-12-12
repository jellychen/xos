local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_location")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system for a generic cross compiler")
    option_end()
end

-- Choose from known targets only. Cross builds must never inherit the host's location service.
local aliases = {
    mingw = "windows", msys = "cygwin", macosx = "macos",
    iphoneos = "ios", iphonesimulator = "ios", watchsimulator = "watchos",
    appletvos = "tvos", appletvsimulator = "tvos",
    applexros = "visionos", xros = "visionos", xrsimulator = "visionos",
    harmony = "harmonyos", ohos = "harmonyos", openharmony = "harmonyos",
    harmonyosopenharmony = "harmonyos", dragonflybsd = "dragonfly",
    sunos = "solaris", illumos = "solaris", hurd = "linux", wasm = "emscripten"
}
local function normalize(name)
    name = (name or ""):lower():gsub("[%s_/%-]", "")
    return aliases[name] or name
end

local platform = normalize(get_config("plat"))
local requested = normalize(get_config("target_os"))
local bsd = {"bsd", "freebsd", "netbsd", "openbsd", "dragonfly"}
if is_plat("cross", "wasm") and (requested == "wasi" or
        table.contains(table.wrap(get_config("toolchain")), "wasi")) then
    platform = "wasi"
elseif is_plat("cross") or (is_plat("bsd") and table.contains(bsd, requested)) or
       (is_plat("android") and requested == "wearos") or
       (is_plat("iphoneos") and requested == "ipados") then
    platform = requested
end

local systems = {"windows", "macos", "linux", "android", "wearos", "ios", "ipados", "watchos",
                 "tvos", "visionos", "harmonyos", "solaris", "aix", "haiku", "cygwin",
                 "emscripten", "wasi"}
if not table.contains(systems, platform) and not table.contains(bsd, platform) then
    platform = "generic"
end

target("location")
    set_kind("static")
    set_basename("xos_location")
    set_languages("cxx20")
    set_exceptions(platform == "wasi" and "no-cxx" or "cxx")
    set_values("location.platform", platform)
    add_includedirs("../..", {public = true})
    add_files("*.cc", "backend/backend.cc")
    add_headerfiles("(cancellation.h)", "(error.h)", "(location.h)", "(location-status.h)",
        "(nmea.h)", "(position.h)", "(position-feed.h)", "(position-future.h)",
        "(request-future.h)", "(request-options.h)", "(system-support.h)", "(thread-model.h)",
        {prefixdir = "components/location"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
target_end()

includes("backend/" .. platform .. "/xmake.lua")

if standalone then
    includes("../../benchmark/location/xmake.lua")
end
