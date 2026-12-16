if os.projectdir() == os.scriptdir() then
    set_project("sme")
end

target("sme")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_files("*.cc", "platform/*.cc", "platform/*/*.cc")
    add_headerfiles("(sme.h)", "(port.h)", "(loan.h)", "(sample.h)", "(message.h)",
        "(types.h)", "(result.h)", "(service.h)", "(options.h)", "(peer.h)", "(wait-set.h)", {prefixdir = "sme"})
    if is_plat("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "solaris") then
        add_syslinks("pthread", {public = true})
    end
target_end()
