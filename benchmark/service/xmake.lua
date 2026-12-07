if not is_plat("macosx", "linux", "windows", "mingw", "bsd", "freebsd", "netbsd",
               "openbsd", "dragonfly", "haiku", "solaris", "aix", "cygwin", "msys") then
    return
end

-- The full wire fixture starts all protocol families. A curated build can build the library alone.
if (get_config("service_protocols") or "") ~= "" then
    return
end

for _, protocol in ipairs({"http", "websocket", "dns", "smtp", "ntp", "mqtt", "imap", "pop3"}) do
    if not has_config("service_" .. protocol) then
        return
    end
end

target("service_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("service")
    add_files("service-tests.cc")
    add_tests("wire", {group = "service-release", timeout = 35})
    on_test(function (target)
        local python = is_host("windows") and "python" or "python3"
        local secure = is_plat("macosx") and has_config("service_tls") and
            has_config("service_ssh") and has_config("service_sftp")
        local tls = secure and "tls" or "plain"
        return os.execv(python, {path.join(target:scriptdir(), "service-tests.py"),
                                 path.absolute(target:targetfile()), tls}) == 0
    end)
target_end()
