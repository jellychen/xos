if os.projectdir() == os.scriptdir() then
    set_project("net-icmp-tracer")
end

local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

target("net-icmp-tracer")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "net-icmp-tracer"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("(icmp-tracer.h)", "(trace-hop.h)", "(trace-options.h)", "(trace-result.h)",
                    {prefixdir = "net-icmp-tracer"})
    add_files("icmp-tracer.cc")

    if wasi then
        set_exceptions("no-cxx")
    elseif not has_config("net_icmp_tracer_stub") then
        set_exceptions("cxx")
        add_deps("link-probe")
        add_defines("XOS_ICMP_TRACER_LINK_PROBE")
    end
target_end()
