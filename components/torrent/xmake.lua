target("torrent")
    set_kind("static")
    set_basename("xos_torrent")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_files("*.cc")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(torrent.h)", "(client.h)", "(peer.h)", "(progress.h)",
                    "(settings.h)", "(source.h)", "(system-support.h)", "(transfer.h)",
                    {prefixdir = "torrent"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    if is_plat("windows", "mingw") then
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
        add_syslinks("ws2_32", {public = true})
    elseif is_plat("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
        add_syslinks("pthread", {public = true})
    end
target_end()
