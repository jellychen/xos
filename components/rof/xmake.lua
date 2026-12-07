target("rof")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/rof"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_deps("common", "zlib")
    add_includedirs(".", "../..", {public = true})
    add_headerfiles("(rof.h)", "(archive.h)", "(file.h)", "(file-info.h)", "(file-system.h)",
        "(directory-entry.h)", "(dump.h)", "(pack.h)", "(result.h)",
        {prefixdir = "components/rof"})
    add_files("archive.cc", "dump.cc", "entry.cc", "file.cc", "file-system.cc", "pack.cc", "path.cc")
    add_installfiles("(README.md)", {prefixdir = "share/nxr/rof"})
target_end()

target("rof-pack")
    set_default(false)
    set_kind("binary")
    set_rundir("$(projectdir)")
    add_deps("rof")
    add_files("rof-pack.cc")
    add_installfiles("(README.md)", {prefixdir = "share/nxr/rof"})
    if is_plat("mingw") then
        add_ldflags("-municode")
    end
target_end()
