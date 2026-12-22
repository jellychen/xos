local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("memberlist")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Select the target OS for a cross compiler")
    option_end()
end

option("memberlist_portable")
    set_default(false)
    set_showmenu(true)
    set_description("Use only host-provided transport and entropy")
option_end()

-- Cross builds must never inherit the build host's socket backend.
local platform = is_plat("cross") and (get_config("target_os") or "generic") or get_config("plat")
platform = (platform or "generic"):lower():gsub("[%s_%-]", "")
if is_plat("cross", "wasm") and ((get_config("target_os") or ""):lower() == "wasi" or
        table.contains(table.wrap(get_config("toolchain")), "wasi")) then
    platform = "wasi"
end

local aliases = {
    mingw = "windows", msys = "cygwin", macosx = "macos", wearos = "android",
    iphoneos = "ios", iphonesimulator = "ios", ipados = "ios",
    appletvos = "tvos", appletvsimulator = "tvos",
    applexros = "visionos", xros = "visionos", xrsimulator = "visionos",
    harmony = "ohos", harmonyos = "ohos", openharmony = "ohos",
    dragonflybsd = "dragonfly", sunos = "solaris", wasm = "emscripten",
}
platform = aliases[platform] or platform
local posix = {
    macos = true, linux = true, android = true, ios = true, tvos = true, visionos = true,
    ohos = true, bsd = true, freebsd = true, netbsd = true, openbsd = true, dragonfly = true,
    solaris = true, aix = true, haiku = true, cygwin = true,
}

target("memberlist")
    set_kind("static")
    set_languages("cxx20")
    add_cxxflags("/utf-8", {tools = "cl"})
    set_values("memberlist.platform", platform)
    set_exceptions(platform == "wasi" and "no-cxx" or "cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("*.cc")
    add_headerfiles(
        "(address.h)", "(backend-types.h)", "(config.h)", "(event.h)", "(memberlist.h)",
        "(node.h)", "(open-result.h)", "(packet.h)", "(result.h)", "(system-support.h)", "(transport.h)", {prefixdir = "memberlist"})
target_end()

if has_config("memberlist_portable") then
    includes("backend/portable/xmake.lua")
elseif platform == "windows" then
    includes("backend/windows/xmake.lua")
elseif posix[platform] then
    includes("backend/posix/xmake.lua")
else
    -- watchOS, Emscripten, WASI, Generic and unknown targets require host transport.
    includes("backend/portable/xmake.lua")
end

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/memberlist/xmake.lua")) then
    includes("../../benchmark/memberlist/xmake.lua")
end
