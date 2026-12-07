local target_os = get_config("target_os")
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

local windows = targets_os("windows", "mingw")
local epoll = targets_os("linux", "android", "harmony")
local kqueue = targets_os("macosx", "iphoneos", "appletvos", "watchos", "applexros",
    "bsd", "freebsd", "netbsd", "openbsd", "dragonfly")
local posix = targets_os("aix", "solaris", "haiku", "cygwin", "msys", "qnx", "illumos", "hurd")

local native = windows or epoll or kqueue or posix
local tls = native and has_config("service_tls")
local openssl_root = get_config("service_openssl_root") or ""
if tls and openssl_root == "" then
    add_requires("openssl3 >=3.0", {alias = "service_openssl"})
end

target("service")
    set_kind("static")
    set_basename("xos_service")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("(service.h)", "(endpoint.h)", "(listen-result.h)", "(http-request.h)",
        "(http-response.h)", "(websocket-event.h)", "(dns-question.h)", "(dns-reply.h)",
        "(dns-answer.h)", "(tls-options.h)", {prefixdir = "service"})
    add_files("dns-reply.cc", "http-request.cc")
    if not native then
        add_files("backend/portable/unsupported.cc")
        return
    end
    set_exceptions("cxx")
    add_files("service.cc", "event-loop-impl.cc", "http-parser.cc", "websocket.cc", "dns-wire.cc")
    add_deps("common")
    if tls then
        add_files("backend/tls/openssl-context.cc", "backend/tls/openssl-session.cc")
        if openssl_root ~= "" then
            add_sysincludedirs(path.join(openssl_root, "include"))
            add_linkdirs(path.join(openssl_root, "lib"), path.join(openssl_root, "lib64"), {public = true})
            if windows and os.isfile(path.join(openssl_root, "lib", "libssl.lib")) then
                add_links("libssl", "libcrypto", {public = true})
            else
                add_links("ssl", "crypto", {public = true})
            end
            if windows then
                add_syslinks("crypt32", "bcrypt", "advapi32", "user32", {public = true})
            end
        else
            add_packages("service_openssl", {public = true})
        end
    else
        add_files("backend/portable/no-tls.cc")
    end
    if windows then
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "_WIN32_WINNT=0x0602")
        add_syslinks("ws2_32", {public = true})
        add_files("backend/windows/iocp.cc")
    elseif epoll or kqueue or posix then
        add_files("backend/posix/backend.cc")
        if epoll then
            add_files("backend/linux/epoll.cc")
        elseif kqueue then
            add_files("backend/macos/kqueue.cc")
        else
            add_files("backend/posix/poll.cc")
        end
        if targets_os("solaris", "illumos") then
            add_syslinks("socket", "nsl", {public = true})
        elseif is_plat("android") then
            set_runtimes("c++_shared")
        end
    end
target_end()
