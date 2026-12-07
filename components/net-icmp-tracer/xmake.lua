local target_os = get_config("target_os")
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

target("net-icmp-tracer")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "net-icmp-tracer"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_net_icmp_tracer")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("(icmp-tracer.h)", "(trace-hop.h)", "(trace-options.h)", "(trace-result.h)",
                    {prefixdir = "net-icmp-tracer"})
    add_files("icmp-tracer.cc")

    if not has_config("net_icmp_tracer_stub") then
        if targets_os("windows", "mingw") then
            set_exceptions("cxx")
            add_files("native-tracer.cc", "backend/windows/tracer.cc")
            add_defines("XOS_ICMP_TRACER_NATIVE", "WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_syslinks("iphlpapi", "ws2_32", {public = true})
        elseif targets_os("linux", "android", "macosx", "iphoneos", "appletvos", "watchos",
                           "applexros", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
            set_exceptions("cxx")
            add_files("native-tracer.cc", "backend/posix/tracer.cc")
            add_defines("XOS_ICMP_TRACER_NATIVE")
            if targets_os("linux", "android") then
                add_files("backend/linux/icmp-socket.cc")
            elseif targets_os("macosx", "iphoneos", "appletvos", "watchos", "applexros") then
                add_files("backend/darwin/icmp-socket.cc")
            end
            if targets_os("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
                add_syslinks("pthread", {public = true})
            elseif is_plat("android") then
                set_runtimes("c++_shared")
            end
        end
    end
target_end()
