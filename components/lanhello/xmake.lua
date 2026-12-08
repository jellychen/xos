local target_os = get_config("target_os")
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

local windows = targets_os("windows", "mingw")
local posix = targets_os("linux", "android", "harmony", "macosx", "iphoneos", "appletvos",
    "watchos", "applexros", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "haiku",
    "aix", "solaris", "cygwin", "msys")
local native = (windows or posix) and not has_config("lanhello_stub")

target("lanhello")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "lanhello"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_lanhello")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("(api-config.h)", "(cancellation.h)", "(device.h)", "(discovery.h)",
        "(lanhello.h)", "(scan-result.h)", "(scan-task.h)", {prefixdir = "lanhello"})
    add_files("cancellation.cc", "discovery.cc", "scan-dispatch.cc", "scan-task.cc")

    if native then
        set_exceptions("cxx")
        if has_config("lanhello_only") then
            -- Use the same Common implementations without configuring its unrelated packages.
            add_files("../../common/numerics/secure-random.cc", "../../common/strings/utf8.cc",
                "../../common/uuid/uuid.cc")
        else
            add_deps("common")
        end
        add_defines("XOS_LANHELLO_NATIVE")
        add_files("browse-cache.cc", "dns-wire.cc", "interface.cc", "io-wakeup.cc", "lanhello.cc",
            "publication.cc", "scan-reactor.cc", "transport.cc")
        if windows then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_syslinks("ws2_32", "iphlpapi", "bcrypt", {public = true})
        elseif targets_os("haiku") then
            add_syslinks("network", {public = true})
        elseif targets_os("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
                          "aix", "solaris", "cygwin", "msys") then
            add_syslinks("pthread", {public = true})
            if targets_os("solaris") then
                add_syslinks("socket", "nsl", {public = true})
            elseif targets_os("aix") then
                add_syslinks("ifaddrs", {public = true})
            end
        elseif targets_os("android") then
            add_syslinks("dl", {public = true})
            if is_plat("android") then
                set_runtimes("c++_shared")
            end
        end
    elseif windows or posix then
        set_exceptions("cxx")
        add_files("unsupported.cc")
    else
        add_defines("XOS_LANHELLO_PORTABLE_ONLY", {public = true})
        set_exceptions("no-cxx")
    end
target_end()
