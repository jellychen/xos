local native_downloads = is_plat("watchos") or has_config("net_native_downloads")

if native_downloads then
    target("net")
        add_files("system-support.cc")
        add_headerfiles("(system-support.h)", {prefixdir = "net"})
        add_includedirs("../..", {public = true})
        add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
        set_kind("static")
        set_languages("cxx20")
        add_deps("common", "link-probe")
        add_files("protocol/ping/*.cc")
        add_headerfiles("(protocol/ping/ping-client.h)", {prefixdir = "net"})
        add_includedirs("..", {public = true})
        add_defines("NXR_NET_NATIVE_DOWNLOADS", {public = true})
        add_frameworks("Foundation", "Security", {public = true})
        add_mxflags("-fobjc-arc", {force = true})
        add_files("core/error.cc", "core/callback-pool.cc", "protocol/http/client-methods.cc",
            "protocol/http/http-completion.cc", "protocol/http/http-fields.cc", "protocol/http/json.cc",
            "protocol/http/response.cc", "protocol/http/apple/http-downloader.mm")
        add_headerfiles("(net.h)", "(core/error.h)", "(core/error-kind.h)", "(core/stop-token.h)",
            "(protocol/http/http-downloader.h)", "(protocol/http/client.h)", "(protocol/http/client-options.h)",
            "(protocol/http/json.h)", "(protocol/http/method.h)", "(protocol/http/request-callbacks.h)",
            "(protocol/http/request-options.h)", "(protocol/http/response.h)",
            "(protocol/http/headers.h)", "(protocol/http/query-params.h)", {prefixdir = "net"})
        on_load(function (target)
            import("core.project.config")
            assert(target:is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros"),
                   "The URLSession HTTP profile requires an Apple target")
            assert(not (config.get("net_full") or config.get("net_ssh") or config.get("net_smb") or
                        config.get("net_capture")),
                   "The URLSession profile supports HTTP(S) only")
        end)
    target_end()
    return
end

local libcurl_root = get_config("libcurl_root")
local has_libcurl_root = libcurl_root and libcurl_root ~= ""
local cares_root = get_config("cares_root")
local libssh2_root = get_config("libssh2_root")
local libsmb2_root = get_config("libsmb2_root")
local pcap_root = get_config("pcap_root")
local target_roots_required = is_plat("iphoneos", "appletvos", "applexros", "harmony")
local full = has_config("net_full")
local production = full or has_config("net_production")
local ssh_enabled = full or has_config("net_ssh")
local smb_enabled = full or has_config("net_smb")
local capture_enabled = full or has_config("net_capture")
local managed_smb2 = smb_enabled and (not libsmb2_root or libsmb2_root == "") and
                     is_plat("macosx", "linux", "windows", "bsd")
local managed_pcap = capture_enabled and (not pcap_root or pcap_root == "") and
                     is_plat("linux", "bsd")
local managed_ssh2 = ssh_enabled and not target_roots_required and
                     (not libssh2_root or libssh2_root == "")
if (not has_libcurl_root and not target_roots_required) or managed_smb2 or managed_ssh2 then
    includes("packages/xmake.lua")
end
if not has_libcurl_root and not target_roots_required then
    -- Keep the patched build distinct from cached copies of the original release.
    add_requires("nxr_net_curl~imap-starttls 8.23.0", {alias = "nxr_net_curl", system = false})
end
if managed_smb2 then
    add_requires("nxr_net_smb2 6.2", {system = false})
end
if managed_pcap then
    add_requires("libpcap")
end
if is_plat("android") and not has_libcurl_root then
    add_requires("c-ares")
end
if managed_ssh2 then
    add_requires("nxr_net_ssh2 1.11.2-dev", {system = false})
end

target("net")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "net"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    add_deps("common", "link-probe")
    add_files("protocol/ping/*.cc")
    add_headerfiles("(protocol/ping/ping-client.h)", {prefixdir = "net"})
    if production then
        add_defines("NXR_NET_PRODUCTION")
    end
    if is_plat("windows", "mingw") then
        add_defines("NOMINMAX")
        add_syslinks("ws2_32", {public = true})
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("android", "harmony") then
        -- Mobile applications link this archive into a JNI/N-API shared library.
        add_cxflags("-fPIC")
    end
    add_includedirs("..", {public = true})
    add_files("core/*.cc",
        "protocol/arp/*.cc", "protocol/capture/packet-decoder.cc",
        "protocol/dhcp/*.cc", "protocol/dns/*.cc", "protocol/file-transfer/*.cc",
        "protocol/ftp/*.cc", "protocol/http/*.cc", "protocol/icmp/*.cc",
        "protocol/imap/*.cc", "protocol/mail/*.cc", "protocol/mqtt/*.cc",
        "protocol/ntp/*.cc", "protocol/pop3/*.cc", "protocol/sftp/*.cc",
        "protocol/smtp/*.cc", "protocol/snmp/*.cc", "protocol/websocket/*.cc")
    add_headerfiles("(net.h)", "(core/error.h)", "(core/error-kind.h)", "(core/stop-token.h)",
        "(core/transfer-options.h)", "(core/url.h)",
        "(protocol/arp/arp-packet.h)", "(protocol/icmp/icmp-packet.h)",
        "(protocol/capture/captured-packet.h)", "(protocol/capture/packet-decoder.h)",
        "(protocol/dhcp/dhcp-client.h)", "(protocol/dhcp/dhcp-lease.h)",
        "(protocol/dns/dns-client.h)", "(protocol/dns/dns-record.h)",
        "(protocol/dns/dns-response.h)", "(protocol/dns/dns-type.h)",
        "(protocol/file-transfer/file-transfer-client.h)",
        "(protocol/http/client.h)", "(protocol/http/client-options.h)", "(protocol/http/headers.h)",
        "(protocol/http/http-downloader.h)",
        "(protocol/http/json.h)",
        "(protocol/http/method.h)", "(protocol/http/query-params.h)", "(protocol/http/request-callbacks.h)",
        "(protocol/http/request-options.h)", "(protocol/http/response.h)",
        "(protocol/mail/mail-client.h)", "(protocol/mail/mail-options.h)",
        "(protocol/mqtt/mqtt-client.h)", "(protocol/mqtt/mqtt-message.h)",
        "(protocol/ntp/ntp-client.h)", "(protocol/ntp/ntp-sample.h)",
        "(protocol/snmp/snmp-client.h)", "(protocol/snmp/snmp-value.h)",
        "(protocol/websocket/websocket-client.h)", "(protocol/websocket/websocket-events.h)",
        "(protocol/websocket/websocket-message.h)", "(protocol/websocket/websocket-message-type.h)",
        "(protocol/websocket/websocket-options.h)",
        {prefixdir = "net"})
    if has_libcurl_root then
        add_sysincludedirs(path.join(libcurl_root, "include"))
        add_linkdirs(path.join(libcurl_root, "lib"), {public = true})
        local links = get_config("libcurl_links") or ""
        if links ~= "" then
            add_links(links:split(","), {public = true})
        else
            add_links(is_plat("windows") and "libcurl" or "curl", {public = true})
        end
        if has_config("libcurl_static") then
            add_defines("CURL_STATICLIB")
        end
    elseif not target_roots_required then
        add_packages("nxr_net_curl", {public = true})
    end
    if is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    end
    if is_plat("android") and (not has_libcurl_root or (cares_root and cares_root ~= "")) then
        add_files("protocol/dns/android/dns-runtime.cc")
        add_headerfiles("(protocol/dns/android/dns-runtime.h)", {prefixdir = "net"})
        if has_libcurl_root then
            add_sysincludedirs(path.join(cares_root, "include"))
            add_linkdirs(path.join(cares_root, "lib"), {public = true})
            add_links("cares", {public = true})
        else
            add_packages("c-ares", {public = true})
        end
    end
    if ssh_enabled then
        add_files("protocol/ssh/*.cc")
        add_defines("NXR_NET_SSH_ENABLED")
        add_headerfiles("(protocol/ssh/*.h)", {prefixdir = "net"})
        if libssh2_root and libssh2_root ~= "" then
            add_sysincludedirs(path.join(libssh2_root, "include"))
            add_linkdirs(path.join(libssh2_root, "lib"), {public = true})
            add_links(is_plat("windows") and "libssh2" or "ssh2", {public = true})
        elseif managed_ssh2 then
            add_packages("nxr_net_ssh2", {public = true})
        end
    end
    if smb_enabled then
        add_files("protocol/smb/*.cc")
        add_headerfiles("(protocol/smb/*.h)", {prefixdir = "net"})
        if is_plat("windows", "mingw") then
            add_defines("_WINDOWS")
        end
        if libsmb2_root and libsmb2_root ~= "" then
            add_sysincludedirs(path.join(libsmb2_root, "include"))
            add_linkdirs(path.join(libsmb2_root, "lib"), {public = true})
        end
        if managed_smb2 then
            add_packages("nxr_net_smb2", {public = true})
        else
            add_syslinks("smb2", {public = true})
        end
    end
    if capture_enabled then
        add_files("protocol/capture/packet-sniffer.cc")
        add_defines("NXR_NET_CAPTURE_ENABLED")
        add_headerfiles("(protocol/capture/packet-sniffer.h)", {prefixdir = "net"})
        if is_plat("windows", "mingw") then
            local npcap = get_config("npcap_root")
            if npcap and npcap ~= "" then
                local libdir = is_arch("x64", "x86_64") and "x64" or (is_arch("arm64", "aarch64") and "ARM64" or "")
                add_sysincludedirs(path.join(npcap, "Include"))
                add_linkdirs(path.join(npcap, "Lib", libdir), {public = true})
            end
            add_links("wpcap", {public = true})
        elseif managed_pcap then
            add_packages("libpcap", {public = true})
        else
            if pcap_root and pcap_root ~= "" then
                add_sysincludedirs(path.join(pcap_root, "include"))
                add_linkdirs(path.join(pcap_root, "lib"), {public = true})
            end
            add_syslinks("pcap", {public = true})
        end
    end
    on_load(function (target)
        import("core.project.config")
        if target:is_plat("iphoneos", "appletvos", "applexros", "harmony") then
            local curl = config.get("libcurl_root")
            local ssh = config.get("libssh2_root")
            assert(curl and curl ~= "", "Use --libcurl_root=PATH for target libcurl with SFTP")
            if config.get("net_ssh") or config.get("net_full") then
                assert(ssh and ssh ~= "", "Use --libssh2_root=PATH for target libssh2")
            end
        end
        if config.get("net_capture") or config.get("net_full") then
            if target:is_plat("iphoneos", "appletvos", "applexros", "android", "harmony") then
                local pcap = config.get("pcap_root")
                assert(pcap and pcap ~= "", "Use --pcap_root=PATH for target libpcap or use PacketDecoder")
            elseif target:is_plat("windows", "mingw") then
                local npcap = config.get("npcap_root")
                assert(npcap and npcap ~= "", "Use --npcap_root=PATH for the Npcap SDK")
            end
        end
    end)
target_end()
