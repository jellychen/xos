if os.projectdir() == os.scriptdir() then
    set_project("val")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))

target("val")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/val"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_exceptions(platform.system == "wasi" and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_headerfiles("(type.h)", "(value.h)", "(codec.h)", {prefixdir = "components/val"})
    add_files("clone.cc", "codec-read.cc", "codec-write.cc", "conversion.cc", "mutation.cc",
              "payload.cc", "value.cc")
    if platform.system == "emscripten" then
        -- Let fallible codec allocations report OUT_OF_MEMORY to the caller.
        add_ldflags("-fexceptions", "-sABORTING_MALLOC=0", {public = true, force = true})
    end
target_end()
