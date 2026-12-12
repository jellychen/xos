local standalone = os.projectdir() == os.scriptdir()
local version = "0.2.0"
if standalone then
    set_project("xos_net_proxy")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
end

includes("targets.lua")
XOS_NET_PROXY_TARGET = xos_net_proxy_target(
    get_config("plat") or os.host(), get_config("target_os"), get_config("toolchain"))
local platform = XOS_NET_PROXY_TARGET
local system = platform.system
local wasi = system == "wasi"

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
    before_build(function (target)
        -- A standalone build can emit system-support.cc's dependency file before its subdirectories.
        os.mkdir(target:dependir())
    end)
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
            TARGET_SYSTEM = system,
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

    if system == "windows" then
        add_files("proxy/proxy-windows.cc", "tun/network-windows.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("wininet", "iphlpapi", "ws2_32", {public = true})
    elseif system == "macos" then
        add_files("proxy/proxy-macos.cc")
        add_frameworks("SystemConfiguration", "CoreFoundation", {public = true})
    elseif platform.gsettings then
        add_rules("xos.net-proxy.gnome")
    else
        add_files("proxy/proxy-unsupported.cc")
    end

    if platform.apple_flow or system == "watchos" then
        add_headerfiles("(tun/apple-packet-flow.h)", {prefixdir = "net-proxy"})
    end
    if platform.apple_flow then
        add_files("tun/apple-packet-flow.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("NetworkExtension", "Foundation", {public = true})
    end

    if system == "linux" then
        add_files("tun/linux-batch-ring.cc", "tun/network-linux.cc")
    elseif system ~= "windows" then
        add_files("tun/network-unsupported.cc")
    end

    if platform.descriptor then
        add_defines("XOS_NET_PROXY_HOST_DEVICE")
        add_files("tun/posix-device.cc")
        if platform.poll then
            add_defines("XOS_NET_PROXY_POLL")
        end
        if system == "solaris" then
            add_syslinks("socket", "nsl", {public = true})
        elseif system == "haiku" then
            add_syslinks("network", {public = true})
        end
    else
        add_files("tun/descriptor-unsupported.cc")
        if platform.portable then
            add_defines("XOS_NET_PROXY_PORTABLE")
        end
    end
target_end()

if standalone then
    includes("../../benchmark/net-proxy/xmake.lua")
end
