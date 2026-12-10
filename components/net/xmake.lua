includes("xmake.config.lua")

local native_downloads = is_plat("watchos") or has_config("net_native_downloads")
local media_http_only = (has_config("audio_only") or has_config("av_only") or
    (has_config("ui_only") and has_config("ui_video"))) and
    not has_config("net_only") and
    get_config("net") ~= true and not has_config("net_full")
local native_features = {http = true, ping = true, arp = true, icmp = true}
local legacy_options = {ssh = "net_ssh", smb = "net_smb", capture = "net_capture"}

-- Benchmark targets consume the same effective settings as the library.
NET_ENABLED = {}
local all_enabled = true
for name, enabled in pairs(NET_PROTOCOLS) do
    local override = legacy_options[name] and get_config(legacy_options[name])
    if type(override) == "boolean" then
        enabled = override
    end
    -- Audio and AV only use the HTTP client and downloader in their standalone builds.
    NET_ENABLED[name] = enabled == true and (not media_http_only or name == "http") and
        (not native_downloads or native_features[name] == true) and
        (name ~= "ping" or not XOS_COMPONENTS or XOS_COMPONENTS["link-probe"])
    all_enabled = all_enabled and NET_ENABLED[name]
end
local use = NET_ENABLED
use.capture = use.capture and (use.arp or use.icmp)

local capture_backend = "unsupported"
if is_plat("linux", "android", "harmony") then
    capture_backend = "linux"
elseif is_plat("macosx", "bsd") then
    capture_backend = "bsd"
elseif is_plat("windows", "mingw") then
    capture_backend = "windows"
end

local mail = use.smtp or use.imap or use.pop3
local transfer = use.ftp or use.sftp
local datagram = use.dhcp or use.ntp or use.snmp or use.ssdp
local http_transport = use.http or use.dns
local curl_transfer = mail or transfer or use.mqtt or use.smb or use.ssh
local io_reactor = curl_transfer or datagram or use.capture
local curl = not native_downloads and (http_transport or use.websocket or io_reactor)
NET_CURL_ENABLED = curl
local production = has_config("net_full") or has_config("net_production")

local curl_root = get_config("libcurl_root")
local use_external_curl = curl_root and curl_root ~= ""
local cares_root = get_config("cares_root")
local ssh_root = get_config("libssh2_root")
local smb_root = get_config("libsmb2_root")
local target_roots_required = is_plat("iphoneos", "appletvos", "applexros", "harmony")
local managed_curl = curl and not use_external_curl and not target_roots_required
local managed_ssh = use.ssh and not target_roots_required and (not ssh_root or ssh_root == "")
local managed_smb = use.smb and (not smb_root or smb_root == "") and
    is_plat("macosx", "linux", "windows", "mingw", "bsd", "android")

if managed_curl or managed_ssh or managed_smb then
    includes("packages/xmake.lua")
end
if managed_curl then
    add_requires("nxr_net_curl~imap-starttls 8.23.0", {
        alias = "nxr_net_curl",
        system = false,
        configs = {
            http = http_transport or use.websocket,
            websocket = use.websocket,
            ftp = use.ftp,
            sftp = use.sftp,
            smtp = use.smtp,
            imap = use.imap,
            pop3 = use.pop3,
            mqtt = use.mqtt,
        },
    })
end
if managed_ssh then
    add_requires("nxr_net_ssh2 1.11.2-dev", {system = false})
end
if managed_smb then
    add_requires("nxr_net_smb2 6.2", {system = false})
end
if curl and is_plat("android") and managed_curl then
    add_requires("c-ares")
end

target("net")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", "..", ".", {public = true})
    add_deps("common")
    add_files("system-support.cc", "core/error.cc", "protocol/http/response.cc",
        "protocol/http/fields.cc")
    add_headerfiles("(net.h)", "(system-support.h)", "(core/error.h)", "(core/error-kind.h)",
        "(core/stop-token.h)", "(core/async-callback.h)", "(protocol/http/response.h)", "(protocol/http/headers.h)",
        {prefixdir = "net"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    for name, enabled in pairs(use) do
        add_defines("NXR_NET_HAS_" .. name:upper() .. "=" .. (enabled and "1" or "0"), {public = true})
    end
    if all_enabled and capture_backend ~= "unsupported" then
        add_defines("NXR_NET_COMPLETE_PROTOCOL_SET")
    end
    if production then
        add_defines("NXR_NET_PRODUCTION")
    end
    if is_plat("windows", "mingw") then
        add_defines("NOMINMAX")
        if curl or use.ping then
            add_syslinks("ws2_32", {public = true})
        end
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("android", "harmony") then
        -- Mobile applications link this archive into a JNI/N-API shared library.
        add_cxflags("-fPIC")
    end

    if http_transport or use.ping or use.websocket or io_reactor then
        add_files("core/callback-pool.cc")
        if is_plat("linux", "bsd") then
            add_syslinks("pthread", {public = true})
        end
    end
    if use.ping then
        add_deps("link-probe")
        add_files("protocol/ping/*.cc")
        add_headerfiles("(protocol/ping/client.h)", {prefixdir = "net"})
    end
    if use.arp then
        add_files("protocol/arp/decoder.cc")
    end
    if use.icmp then
        add_files("protocol/icmp/decoder.cc")
    end
    if use.arp or use.icmp then
        add_files("protocol/capture/packet-decoder.cc")
        add_headerfiles("(protocol/arp/packet.h)", "(protocol/icmp/packet.h)",
            "(protocol/capture/packet-decoder.h)", "(protocol/capture/packet.h)",
            {prefixdir = "net"})
    end

    if native_downloads then
        add_defines("NXR_NET_NATIVE_DOWNLOADS", {public = true})
        if use.http then
            add_frameworks("Foundation", "Security", {public = true})
            add_mxflags("-fobjc-arc", {force = true})
            add_files("protocol/http/apple/downloader.mm")
        end
    end
    if curl then
        add_files("core/curl-support.cc", "core/url.cc")
        add_headerfiles("(core/url.h)", {prefixdir = "net"})
        if use_external_curl then
            -- libc wrapper headers rely on the compiler's default /usr/include order.
            if not (is_plat("linux", "bsd") and path.absolute(curl_root) == "/usr") then
                add_sysincludedirs(path.join(curl_root, "include"), {public = true})
                add_linkdirs(path.join(curl_root, "lib"), {public = true})
            end
            local links = get_config("libcurl_links") or ""
            if links ~= "" then
                add_links(links:split(","), {public = true})
            else
                add_links(is_plat("windows") and "libcurl" or "curl", {public = true})
            end
            if has_config("libcurl_static") then
                add_defines("CURL_STATICLIB", {public = true})
            end
        elseif managed_curl then
            add_packages("nxr_net_curl", {public = true})
        end
        if is_plat("android") and (managed_curl or (cares_root and cares_root ~= "")) then
            add_files("protocol/dns/android/runtime.cc")
            add_headerfiles("(protocol/dns/android/runtime.h)", {prefixdir = "net"})
            if managed_curl then
                add_packages("c-ares", {public = true})
            else
                add_sysincludedirs(path.join(cares_root, "include"))
                add_linkdirs(path.join(cares_root, "lib"), {public = true})
                add_links("cares", {public = true})
            end
        end
    end
    if io_reactor then
        add_files("core/io-reactor.cc")
    end
    if curl_transfer then
        add_files("core/curl-transfer.cc")
        add_headerfiles("(core/transfer-options.h)", {prefixdir = "net"})
    end
    if datagram then
        add_files("core/datagram.cc")
    end

    if http_transport then
        add_headerfiles("(protocol/http/client-options.h)", "(protocol/http/request-options.h)",
            "(protocol/http/query-params.h)", {prefixdir = "net"})
        add_files("protocol/http/completion.cc")
    end
    if http_transport and not native_downloads then
        add_files("protocol/http/client-impl.cc", "protocol/http/cookie-store.cc",
            "protocol/http/reactor.cc", "protocol/http/transfer.cc")
    end
    if not native_downloads and (http_transport or use.websocket) then
        add_files("protocol/http/curl-headers.cc")
    end
    if use.http then
        add_files("protocol/http/client-methods.cc", "protocol/http/json.cc")
        if not native_downloads then
            add_files("protocol/http/client.cc", "protocol/http/downloader.cc")
        end
        add_headerfiles("(protocol/http/client.h)", "(protocol/http/downloader.h)",
            "(protocol/http/json.h)", "(protocol/http/method.h)", "(protocol/http/request-callbacks.h)",
            {prefixdir = "net"})
    end
    if use.dns then
        add_files("protocol/dns/*.cc")
        add_headerfiles("(protocol/dns/client.h)", "(protocol/dns/record.h)",
            "(protocol/dns/response.h)", "(protocol/dns/type.h)", {prefixdir = "net"})
    end
    if use.websocket then
        add_files("protocol/websocket/*.cc")
        add_headerfiles("(protocol/websocket/client.h)", "(protocol/websocket/events.h)",
            "(protocol/websocket/message.h)", "(protocol/websocket/message-type.h)",
            "(protocol/websocket/options.h)", {prefixdir = "net"})
    end
    if transfer then
        add_files("protocol/file-transfer/*.cc")
        add_headerfiles("(protocol/file-transfer/client.h)", {prefixdir = "net"})
    end
    if mail then
        add_files("protocol/mail/*.cc")
        add_headerfiles("(protocol/mail/client.h)", "(protocol/mail/options.h)", {prefixdir = "net"})
    end
    for _, name in ipairs({"ftp", "sftp", "smtp", "imap", "pop3", "dhcp", "ntp", "snmp", "mqtt"}) do
        if use[name] then
            add_files(path.join("protocol", name, "*.cc"))
        end
    end
    if use.dhcp then
        add_headerfiles("(protocol/dhcp/client.h)", "(protocol/dhcp/lease.h)", {prefixdir = "net"})
    end
    if use.ntp then
        add_headerfiles("(protocol/ntp/client.h)", "(protocol/ntp/sample.h)", {prefixdir = "net"})
    end
    if use.snmp then
        add_headerfiles("(protocol/snmp/client.h)", "(protocol/snmp/value.h)", {prefixdir = "net"})
    end
    if use.ssdp then
        add_files("protocol/ssdp/*.cc")
        add_headerfiles("(protocol/ssdp/client.h)", "(protocol/ssdp/device.h)", "(protocol/ssdp/options.h)",
            {prefixdir = "net"})
    end
    if use.mqtt then
        add_headerfiles("(protocol/mqtt/client.h)", "(protocol/mqtt/message.h)", {prefixdir = "net"})
    end
    if use.ssh then
        add_files("protocol/ssh/*.cc")
        add_defines("NXR_NET_SSH_ENABLED")
        add_headerfiles("(protocol/ssh/*.h)", {prefixdir = "net"})
        if managed_ssh then
            add_packages("nxr_net_ssh2", {public = true})
        elseif ssh_root and ssh_root ~= "" then
            add_sysincludedirs(path.join(ssh_root, "include"))
            add_linkdirs(path.join(ssh_root, "lib"), {public = true})
            add_links(is_plat("windows") and "libssh2" or "ssh2", {public = true})
        end
    end
    if use.smb then
        add_files("protocol/smb/*.cc")
        add_headerfiles("(protocol/smb/*.h)", {prefixdir = "net"})
        if is_plat("windows", "mingw") then
            add_defines("_WINDOWS")
        end
        if managed_smb then
            add_packages("nxr_net_smb2", {public = true})
        else
            if smb_root and smb_root ~= "" then
                add_sysincludedirs(path.join(smb_root, "include"))
                add_linkdirs(path.join(smb_root, "lib"), {public = true})
            end
            add_syslinks("smb2", {public = true})
        end
    end
    if use.capture then
        add_files("protocol/capture/packet-sniffer.cc", "protocol/capture/file-reader.cc",
            "protocol/capture/link.cc")
        add_defines("NXR_NET_CAPTURE_ENABLED")
        add_headerfiles("(protocol/capture/packet-sniffer.h)", {prefixdir = "net"})
        add_files(path.join("protocol/capture/backend", capture_backend, "live-capture.cc"))
        if capture_backend == "windows" then
            add_syslinks("iphlpapi", {public = true})
        end
    end

    if native_downloads then
        on_load(function (target)
            assert(target:is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros"),
                   "The URLSession HTTP profile requires an Apple target")
        end)
    elseif target_roots_required then
        on_load(function (target)
            import("core.project.config")
            if target:values("net.requires_curl") then
                local root = config.get("libcurl_root")
                assert(root and root ~= "", "Use --libcurl_root=PATH for the enabled Net protocols")
            end
            if target:values("net.requires_ssh") then
                local root = config.get("libssh2_root")
                assert(root and root ~= "", "Use --libssh2_root=PATH for the enabled SSH client")
            end
        end)
        if curl then
            set_values("net.requires_curl", true)
        end
        if use.ssh then
            set_values("net.requires_ssh", true)
        end
    end
target_end()
