target("torrent_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    add_deps("torrent")
    if XOS_TORRENT_NATIVE then
        set_exceptions("cxx")
        add_files("torrent-tests.cc", {cxflags = is_plat("windows") and "/utf-8" or nil})
        add_tests("loopback", {timeout = 90})
    else
        if XOS_TORRENT_WASM then
            set_exceptions("no-cxx")
        end
        add_files("unsupported-tests.cc")
        add_tests("unsupported", {timeout = 10})
    end
target_end()

if XOS_TORRENT_NATIVE then
    target("torrent_bench")
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("torrent")
        add_files("torrent-bench.cc")
    target_end()
end
