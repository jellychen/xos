local target_os = get_config("target_os")
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

target("link-probe")
    set_kind("static")
    set_basename("xos_link_probe")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(link-probe.h)", "(options.h)", "(result.h)", "(hop.h)", "(sample.h)",
                    "(statistics.h)", "(system-support.h)", {prefixdir = "link-probe"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_headerfiles("../../common/thread/(stop-*.h)", {prefixdir = "common/thread"})
    add_files("link-probe.cc", "hop.cc", "system-support.cc")

    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if targets_os("android", "harmony", "harmonyos", "ohos") then
        add_cxflags("-fPIC")
    end

    if targets_os("windows", "mingw") then
        add_files("async-worker.cc", "backend/socket.cc", "backend/windows/icmp.cc")
        add_defines("XOS_LINK_PROBE_NATIVE", "WIN32_LEAN_AND_MEAN", "NOMINMAX")
        add_syslinks("iphlpapi", "ws2_32", {public = true})
    else
        local platform
        if targets_os("linux", "android", "harmony", "harmonyos", "ohos") then
            platform = "linux"
        elseif targets_os("macosx", "iphoneos", "appletvos", "watchos", "applexros", "xros") then
            platform = "darwin"
        elseif targets_os("bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "posix") then
            platform = "bsd"
        end
        if platform then
            add_defines("XOS_LINK_PROBE_NATIVE")
            if platform == "linux" then
                add_defines("XOS_LINK_PROBE_LINUX_ERROR_QUEUE")
            end
            add_files("async-worker.cc", "backend/socket.cc", "backend/posix/*.cc")
            add_files("backend/" .. platform .. "/icmp-socket.cc")
            if targets_os("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "posix") then
                add_syslinks("pthread", {public = true})
            end
        end
    end
target_end()
