if os.projectdir() == os.scriptdir() then
    set_project("env")
end

includes("../../common/platform.lua")
local target_os = (get_config("target_os") or ""):lower()
local platform = xos_common_platform(get_config("plat") or os.host(), target_os,
    get_config("toolchain")).system
if platform == "harmony" then
    platform = "harmonyos"
elseif platform == "ios" and target_os == "ipados" then
    platform = "ipados"
elseif platform == "android" and target_os == "wearos" then
    platform = "wearos"
end

target("env")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(env.h)", {prefixdir = "components/env"})
    add_files("env.cc")
target_end()

includes("platform/" .. platform .. "/xmake.lua")
