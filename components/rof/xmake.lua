if os.projectdir() == os.scriptdir() then
    set_project("rof")
end

target("rof")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/rof"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_deps("common")
    add_includedirs(".", "../..", {public = true})
    add_headerfiles("(rof.h)", "(archive.h)", "(file.h)", "(file-info.h)", "(file-system.h)",
        "(directory-entry.h)", "(dump.h)", "(pack.h)", "(result.h)",
        {prefixdir = "components/rof"})
    if XOS_ROF_STUB then
        add_defines("XOS_ROF_UNSUPPORTED")
        add_files("unsupported.cc")
        if XOS_COMMON_PLATFORM.system == "wasi" then
            -- Inline Result accessors must use the same exception ABI as WASI libc++.
            add_cxxflags("-fno-exceptions", {force = true, public = true})
        end
    else
        add_deps("zlib")
        add_files("archive.cc", "dump.cc", "entry.cc", "file.cc", "file-system.cc", "pack.cc", "path.cc")
        if is_plat("windows", "mingw") then
            add_defines("NOMINMAX")
        end
    end
    add_installfiles("(README.md)", {prefixdir = "share/nxr/rof"})
target_end()

target("rof-pack")
    set_default(false)
    set_kind("binary")
    set_rundir("$(projectdir)")
    add_deps("rof")
    if XOS_COMMON_PLATFORM.system == "emscripten" then
        set_filename("rof-pack.js")
    elseif XOS_COMMON_PLATFORM.system == "wasi" then
        set_filename("rof-pack.wasm")
    end
    add_files("rof-pack.cc")
    if XOS_ROF_STUB then
        add_defines("XOS_ROF_UNSUPPORTED")
    end
    add_installfiles("(README.md)", {prefixdir = "share/nxr/rof"})
    if is_plat("mingw") then
        add_ldflags("-municode")
    end
target_end()
