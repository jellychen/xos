if os.projectdir() == os.scriptdir() then
    set_project("toml")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

option("toml_file_io")
    set_default(platform.system ~= "generic")
    set_showmenu(true)
    set_description("Enable TOML file loading on targets with a filesystem")
option_end()

target("toml")
    set_kind("static")
    if platform.system == "wasi" then
        add_cxxflags("-fno-exceptions", {public = true, force = true})
    elseif platform.system == "emscripten" then
        add_cxxflags("-fexceptions", {public = true, force = true})
        add_ldflags("-fexceptions", {public = true, force = true})
    elseif platform.system ~= "generic" then
        set_exceptions("cxx")
    end
    if not has_config("toml_file_io") then
        add_defines("XOS_TOML_NO_FILE_IO")
    end
    if platform.system == "wasi" or platform.system == "generic" or not has_config("toml_file_io") then
        -- toml++ 3.5.1 builds its ifstream helper even for text-only users. Omit it in
        -- the private implementation copy. XOS opens files through the native C runtime.
        add_defines("XOS_TOML_PORTABLE_PARSER")
        on_load(function (target)
            target:add("includedirs", target:autogendir())
        end)
        before_build(function (target)
            local source = io.readfile(path.join(target:scriptdir(), "vendor", "toml.hpp"))
            local first = source:find("std::ifstream file;", 1, true)
            local last = source:find("#undef TOML_PARSE_FILE_ERROR", 1, true)
            assert(first and last and first < last, "Expected the toml++ 3.5.1 file reader")
            local content = source:sub(1, first - 1):gsub("#include <fstream>", "") ..
                'TOML_PARSE_FILE_ERROR("unsupported", file_path_str);\n' .. source:sub(last)
            local output = path.join(target:autogendir(), "toml-portable.hpp")
            if not os.isfile(output) or io.readfile(output) ~= content then
                os.mkdir(target:autogendir())
                io.writefile(output, content)
            end
        end)
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(toml.h)", "(toml-error.h)", "(vendor/toml.hpp)",
        {prefixdir = "components/toml"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("toml.cc")
target_end()
