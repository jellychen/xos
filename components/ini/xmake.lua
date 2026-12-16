if os.projectdir() == os.scriptdir() then
    set_project("ini")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

option("ini_file_io")
    set_default(platform.system ~= "generic")
    set_showmenu(true)
    set_description("Enable INI file loading on targets with a filesystem")
option_end()

target("ini")
    set_kind("static")
    if platform.system == "wasi" then
        set_exceptions("no-cxx")
    elseif platform.system == "emscripten" then
        set_exceptions("cxx")
        add_ldflags("-fexceptions", {public = true, force = true})
    elseif platform.system ~= "generic" then
        set_exceptions("cxx")
    end
    if not has_config("ini_file_io") then
        add_defines("XOS_INI_NO_FILE_IO")
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(ini.h)", {prefixdir = "components/ini"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("ini.cc")
target_end()
