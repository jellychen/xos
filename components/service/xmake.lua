if os.projectdir() == os.scriptdir() then
    set_project("service")
end

-- Match the target SDK, never the host OS of a cross build.
local platform = get_config("plat") or os.host()
if is_plat("cross", "bsd") then
    platform = get_config("target_os") or platform
end
if is_plat("cross", "wasm") and table.contains(table.wrap(get_config("toolchain")), "wasi") then
    platform = "wasi"
end
platform = platform:lower():gsub("[%s_%-]", "")
local function targets_os(...)
    return table.contains({...}, platform)
end

local windows = targets_os("windows", "mingw")
local apple = targets_os("macos", "macosx", "ios", "iphoneos", "ipados", "watchos",
    "tvos", "appletvos", "visionos", "xros", "applexros")
local epoll = targets_os("linux", "android", "wearos", "harmony", "harmonyos", "ohos", "openharmony")
local kqueue = apple or targets_os("bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "dragonflybsd")
local posix = targets_os("posix", "aix", "solaris", "sunos", "haiku", "cygwin", "msys",
    "qnx", "illumos", "hurd")

local protocols = {"http", "websocket", "dns", "smtp", "ntp", "mqtt", "imap", "pop3", "ssh", "sftp"}
local selection = get_config("service_protocols") or ""
local selected = {}
local invalid_protocol
if selection ~= "" then
    for part in (selection .. ","):gmatch("(.-),") do
        local name = part:match("^%s*(.-)%s*$"):lower()
        if not table.contains(protocols, name) then
            invalid_protocol = name
            break
        end
        selected[name] = true
    end
end

local function enabled(protocol)
    return (selection == "" or selected[protocol]) and has_config("service_" .. protocol)
end

local web_or_mail = enabled("http") or enabled("websocket") or enabled("smtp") or
    enabled("imap") or enabled("pop3")
local tls = (apple or windows) and has_config("service_tls") and web_or_mail
local ssh = (apple or windows) and (enabled("ssh") or enabled("sftp"))
local native = (windows or epoll or kqueue or posix) and
    (web_or_mail or enabled("dns") or enabled("ntp") or enabled("mqtt") or ssh)

target("service")
    on_load(function ()
        if invalid_protocol == "" then
            raise("Empty entry in --service_protocols")
        elseif invalid_protocol then
            raise("Unknown service protocol: %s", invalid_protocol)
        end
    end)
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(service.h)", "(system-support.h)", {prefixdir = "service"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("system-support.cc", "listener-batch.cc", "protocol/dns/dns-reply.cc", "protocol/http/http-request.cc",
              "protocol/http/http-response.cc")
    if not native then
        add_files("backend/portable/unsupported.cc")
        target_end()
        return
    end
    set_exceptions("cxx")
    add_defines("XOS_SERVICE_NATIVE")
    add_files("service.cc", "event-loop-impl.cc")
    for _, protocol in ipairs(protocols) do
        add_defines("XOS_SERVICE_" .. protocol:upper() .. "=" .. (enabled(protocol) and "1" or "0"))
    end
    if enabled("http") or enabled("websocket") then
        add_files("protocol/http/http-parser.cc")
    end
    if enabled("websocket") then
        add_files("protocol/websocket/websocket.cc")
    end
    if enabled("dns") then
        add_files("protocol/dns/dns-wire.cc")
    end
    if enabled("smtp") then
        add_files("protocol/smtp/smtp.cc")
    end
    if enabled("ntp") then
        add_files("protocol/ntp/ntp.cc")
    end
    if enabled("mqtt") then
        add_files("protocol/mqtt/mqtt.cc")
    end
    if enabled("websocket") or enabled("mqtt") then
        add_files("../../common/strings/utf8.cc")
    end
    if enabled("imap") or enabled("pop3") then
        add_files("protocol/mailbox/mailbox.cc")
    end
    if enabled("imap") then
        add_files("protocol/imap/imap.cc")
    end
    if enabled("pop3") then
        add_files("protocol/pop3/pop3.cc")
    end
    add_defines("XOS_SERVICE_NATIVE_SSH=" .. (ssh and "1" or "0"))
    add_defines("XOS_SERVICE_NATIVE_TLS=" .. (tls and "1" or "0"))
    if tls or ssh then
        add_files("identity-bytes.cc")
    end
    if apple and (tls or ssh) then
        add_files("backend/macos/identity.cc")
        add_frameworks("Security", "CoreFoundation", {public = true})
        add_cxflags("-Wno-deprecated-declarations", {tools = {"clang", "clangxx"}})
    end
    if ssh or enabled("websocket") then
        add_files("../../common/strings/base64.cc")
    end
    if ssh then
        add_files("protocol/ssh/server.cc", "protocol/ssh/pem-key.cc")
        if windows then
            add_files("backend/windows/ssh-context.cc", "backend/windows/ssh-crypto.cc")
            add_syslinks("bcrypt", {public = true})
        else
            add_files("backend/macos/ssh-context.cc", "backend/macos/ssh-crypto.cc")
        end
        if enabled("sftp") then
            add_files("protocol/sftp/sftp.cc")
        end
    end
    if windows and (tls or ssh) then
        add_files("backend/windows/identity.cc")
        add_syslinks("crypt32", "ncrypt", {public = true})
    end
    if tls and apple then
        add_files("backend/macos/tls-context.cc", "backend/macos/tls-session.cc")
    elseif tls and windows then
        add_files("backend/windows/tls-context.cc", "backend/windows/tls-session.cc")
        add_syslinks("secur32", {public = true})
    else
        add_files("backend/portable/no-tls.cc")
    end
    if windows then
        -- The SSH key exchange uses the raw-secret KDF introduced in Windows 8.1.
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", ssh and "_WIN32_WINNT=0x0603" or "_WIN32_WINNT=0x0602")
        add_syslinks("ws2_32", {public = true})
        add_files("backend/windows/iocp.cc")
    elseif epoll or kqueue or posix then
        add_files("backend/posix/backend.cc", "backend/posix/poll.cc")
        if epoll then
            add_defines("XOS_SERVICE_NATIVE_READINESS")
            add_files("backend/linux/epoll.cc")
        elseif kqueue then
            add_defines("XOS_SERVICE_NATIVE_READINESS")
            add_files("backend/macos/kqueue.cc")
        end
        if targets_os("solaris", "sunos", "illumos") then
            add_syslinks("socket", "nsl", {public = true})
        elseif targets_os("haiku") then
            add_syslinks("network", {public = true})
        elseif is_plat("android") then
            set_runtimes("c++_shared")
        end
    end
target_end()
