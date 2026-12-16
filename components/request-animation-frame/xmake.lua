if os.projectdir() == os.scriptdir() then
    set_project("request-animation-frame")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain")).system
if platform == "harmony" then
    platform = "harmonyos"
end

target("request-animation-frame")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_files("request-animation-frame.cc", "animation.cc")
    add_headerfiles("(*.h)", {prefixdir = "components/request-animation-frame"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
target_end()

includes("platform/" .. platform .. "/xmake.lua")
