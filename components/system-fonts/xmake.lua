local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("system-fonts")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system of a cross target")
    option_end()
end

-- Resolve the target ABI independently of the build host and other project modules.
local aliases = {
    macosx = "macos", iphoneos = "ios", appletvos = "tvos", applexros = "visionos",
    xros = "visionos", mingw = "windows", msys = "cygwin", sunos = "solaris",
    dragonflybsd = "dragonfly", ohos = "harmonyos", harmony = "harmonyos",
    openharmony = "harmonyos", harmonyosopenharmony = "harmonyos"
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

target("system-fonts")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs(".", {public = true})
    if not standalone then
        add_includedirs("../..", {public = true})
    end
    add_headerfiles("(system-fonts.h)", {prefixdir = "components/system-fonts"})
    add_files("*.cc", "platform/files.cc")
    before_build(function (target)
        -- Top-level sources may finish before a platform job creates the dependency tree.
        os.mkdir(target:dependir())
    end)
target_end()

includes("platform/" .. platform .. "/xmake.lua")
if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/system-fonts/xmake.lua")) then
    includes("../../benchmark/system-fonts/xmake.lua")
end
