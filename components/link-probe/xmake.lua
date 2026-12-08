local target_os = get_config("target_os")
local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (target_os == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

option("link_probe_cares_root")
    set_default("")
    set_showmenu(true)
    set_description("Prefix containing c-ares 1.34.9+ headers and a static library")
option_end()

local platform
if targets_os("windows", "mingw") then
    platform = "windows"
elseif targets_os("linux", "android", "harmony", "harmonyos", "ohos") then
    platform = "linux"
elseif targets_os("macosx", "iphoneos", "appletvos", "watchos", "applexros", "xros") then
    platform = "darwin"
elseif targets_os("bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "posix") then
    platform = "bsd"
end

local cares_root = get_config("link_probe_cares_root")
if platform and (not cares_root or cares_root == "") then
    includes("c-ares-package.lua")
    add_requires("xos_link_probe_cares 1.34.9")
end

target("link-probe")
    set_kind("static")
    set_basename("xos_link_probe")
    set_languages("cxx20")
    set_exceptions(wasi and "no-cxx" or "cxx")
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

    if platform then
        add_defines("XOS_LINK_PROBE_NATIVE")
        add_files("backend/host-resolution.cc", "backend/native-loop.cc", "backend/reactor.cc",
                  "backend/socket.cc")
        if cares_root and cares_root ~= "" then
            add_sysincludedirs(path.join(cares_root, "include"))
            local libdir = path.join(cares_root, "lib")
            local archive
            if platform == "windows" then
                for _, name in ipairs({"cares_static.lib", "libcares_static.a", "cares.lib", "libcares.a"}) do
                    local candidate = path.join(libdir, name)
                    if os.isfile(candidate) then
                        archive = candidate
                        break
                    end
                end
                add_defines("CARES_STATICLIB")
            else
                archive = path.join(libdir, "libcares.a")
            end
            on_load(function (target)
                assert(archive and os.isfile(archive),
                       "link_probe_cares_root must contain a static c-ares library in lib")
                target:add("links", archive, {public = true})
            end)
        else
            add_packages("xos_link_probe_cares", {public = true})
        end

        if platform == "windows" then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_files("backend/windows/icmp.cc")
            add_syslinks("iphlpapi", "ws2_32", "advapi32", {public = true})
        else
            if platform == "linux" then
                add_defines("XOS_LINK_PROBE_EPOLL", "XOS_LINK_PROBE_LINUX_ERROR_QUEUE")
            end
            add_files("backend/posix/*.cc", "backend/" .. platform .. "/icmp-socket.cc")
            if platform == "darwin" then
                add_syslinks("resolv", {public = true})
            end
            if targets_os("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "posix") then
                add_syslinks("pthread", {public = true})
            end
        end
    end
target_end()
