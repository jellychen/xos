local standalone = os.projectdir() == os.scriptdir()
local version = "0.2.0"
if standalone then
    set_project("xos_net_proxy")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
end

local target_os = get_config("target_os")
local wasi = is_plat("wasi") or target_os == "wasi" or
    (is_plat("wasm", "cross") and table.contains(table.wrap(get_config("toolchain")), "wasi"))
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

rule("xos.net-proxy.gnome")
    on_load(function (target)
        import("lib.detect.find_package")
        local host = os.host()
        local native_arch = target:arch() == os.arch()
        local native_platform = target:is_plat(host) or
            (host == "bsd" and target:is_plat("freebsd", "openbsd", "netbsd", "dragonfly"))
        local pkgconfig_libdir = os.getenv("PKG_CONFIG_LIBDIR")
        local pkgconfig_sysroot = os.getenv("PKG_CONFIG_SYSROOT_DIR")
        local target_pkgconfig = pkgconfig_libdir and pkgconfig_libdir ~= "" and
            pkgconfig_sysroot and pkgconfig_sysroot ~= "" and pkgconfig_sysroot ~= "/"
        local gio
        if (native_arch and native_platform) or target_pkgconfig then
            gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
        end
        if gio then
            target:add("defines", "XOS_NET_PROXY_HAVE_GIO")
            target:add("files", path.join(target:scriptdir(), "proxy/proxy-gnome.cc"))
            target:add("sysincludedirs", gio.sysincludedirs or gio.includedirs or {})
            target:add("linkdirs", gio.linkdirs or {}, {public = true})
            target:add("links", gio.links or {}, {public = true})
        else
            target:add("files", path.join(target:scriptdir(), "proxy/proxy-unsupported.cc"))
        end
    end)
rule_end()

rule("xos.net-proxy.sdk")
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("headers") == false or
            option.get("libraries") == false then
            return
        end

        local cmakedir = path.join(target:libdir(), "cmake", "XOSNetProxy")
        local function link_interface(key)
            return table.concat(table.unique(table.wrap(target:get(key, {interface = true}))), ";")
        end
        local major, minor = version:match("^(%d+)%.(%d+)")
        local fields = {
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            ARCHIVE = path.filename(target:targetfile()),
            SYSTEM_LIBRARIES = link_interface("syslinks"),
            FRAMEWORKS = link_interface("frameworks"),
            USES_GIO = table.contains(table.wrap(target:get("defines")),
                "XOS_NET_PROXY_HAVE_GIO") and "TRUE" or "FALSE",
            WASI_NO_EXCEPTIONS = wasi and "TRUE" or "FALSE",
            VERSION = version,
            VERSION_MAJOR = major,
            VERSION_MINOR = minor
        }
        os.mkdir(cmakedir)
        for _, file in ipairs({"XOSNetProxyConfig.cmake", "XOSNetProxyConfigVersion.cmake"}) do
            local source = path.join(target:scriptdir(), "cmake", file .. ".in")
            local content = io.readfile(source):gsub("@([A-Z_]+)@", fields)
            io.writefile(path.join(cmakedir, file), content)
        end
    end)
    after_uninstall(function (target)
        if target:installdir() then
            local cmakedir = path.join(target:libdir(), "cmake", "XOSNetProxy")
            os.tryrm(path.join(cmakedir, "XOSNetProxyConfig.cmake"))
            os.tryrm(path.join(cmakedir, "XOSNetProxyConfigVersion.cmake"))
        end
    end)
rule_end()

target("net-proxy")
    set_kind("static")
    set_basename("xos_net_proxy")
    set_version(version)
    add_rules("xos.net-proxy.sdk")
    set_languages("cxx20")
    if wasi then
        add_cxxflags("-fno-exceptions", {public = true})
    else
        set_exceptions("cxx")
    end
    add_includedirs("..", "../..", {public = true})
    add_files("system-support.cc", "proxy/system-proxy.cc", "tun/packet-device.cc",
        "tun/virtual-network.cc", "tun/async-virtual-network.cc", "tun/packet-event-queue.cc")
    add_headerfiles("(net-proxy.h)", "(result.h)", "(system-support.h)", "(proxy/proxy-options.h)",
        "(proxy/system-proxy.h)", "(tun/network-options.h)", "(tun/packet-device.h)",
        "(tun/packet-read-slot.h)", "(tun/packet-write-result.h)", "(tun/traffic-stats.h)",
        "(tun/virtual-network.h)", "(tun/async-virtual-network.h)", "(tun/packet-completions.h)",
        {prefixdir = "net-proxy"})
    add_headerfiles("../../common/(time/deadline.h)", "../../common/(types/result.h)",
        "../../common/(types/system-support.h)",
        {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/net-proxy"})

    if targets_os("windows", "mingw") then
        add_files("proxy/proxy-windows.cc", "tun/network-windows.cc",
            "tun/descriptor-unsupported.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("wininet", "iphlpapi", "ws2_32", {public = true})
    elseif targets_os("macos", "macosx") then
        add_files("proxy/proxy-macos.cc")
        add_frameworks("SystemConfiguration", "CoreFoundation", {public = true})
    elseif targets_os("linux", "bsd", "freebsd", "openbsd", "netbsd", "dragonfly") then
        add_rules("xos.net-proxy.gnome")
    else
        add_files("proxy/proxy-unsupported.cc")
    end

    if targets_os("macosx", "macos", "iphoneos", "ios", "appletvos", "tvos",
                  "applexros", "visionos") then
        add_files("tun/apple-packet-flow.mm", {mxxflags = "-fobjc-arc"})
        add_headerfiles("(tun/apple-packet-flow.h)", {prefixdir = "net-proxy"})
        add_frameworks("NetworkExtension", "Foundation", {public = true})
    end

    if targets_os("linux") then
        add_files("tun/linux-batch-ring.cc", "tun/network-linux.cc")
    elseif not targets_os("windows", "mingw") then
        add_files("tun/network-unsupported.cc")
    end

    if targets_os("linux", "android", "harmony", "harmonyos", "ohos", "macos", "macosx",
                   "ios", "iphoneos", "appletvos", "tvos", "applexros", "visionos", "watchos",
                   "bsd", "freebsd", "openbsd", "netbsd", "dragonfly", "cygwin", "solaris", "aix",
                   "haiku", "qnx") then
        add_defines("XOS_NET_PROXY_HOST_DEVICE")
        add_files("tun/posix-device.cc")
    elseif not targets_os("windows", "mingw") then
        add_files("tun/descriptor-unsupported.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/net-proxy/xmake.lua")
end
