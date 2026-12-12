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

local test_targets = {"service_tests"}
if is_plat("macosx") then
    table.insert(test_targets, "service_poll_tests")
end

-- Exercise the no-sockets implementation even on hosts with a native transport.
target("service_unsupported_tests")
    set_kind("binary")
    set_default(false)
    add_includedirs("../../components", "../..")
    add_files("unsupported-tests.cc", "../../components/service/backend/portable/unsupported.cc",
              "../../components/service/system-support.cc", "../../components/service/listener-batch.cc")
    add_tests("unsupported", {group = "service-release", timeout = 15})
target_end()

for _, name in ipairs(test_targets) do
    target(name)
        set_kind("binary")
        set_default(false)
        set_exceptions("cxx")
        add_deps("service")
        add_files("service-tests.cc")
        if name == "service_poll_tests" then
            add_files("kqueue-unavailable.cc")
        end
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
end

target("service_protocol_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("service")
    add_files("protocol-tests.cc", "dns-tests.cc", "http-tests.cc", "websocket-tests.cc")
    add_files("mail-tests.cc", "mqtt-tests.cc")
    local native_ssh = is_plat("macosx", "windows", "mingw")
    if has_config("service_sftp") then
        add_defines("XOS_TEST_SERVICE_SFTP")
        add_files("sftp-tests.cc")
        if not native_ssh then
            add_files("../../components/service/protocol/sftp/sftp.cc")
        end
    end
    if has_config("service_ssh") then
        add_defines("XOS_TEST_SERVICE_SSH")
        add_files("ssh-key-tests.cc")
        if not native_ssh then
            add_files("../../components/service/identity-bytes.cc",
                      "../../components/service/protocol/ssh/pem-key.cc")
        end
    end
    add_tests("protocols", {group = "service-release", timeout = 15})
    on_test(function (target)
        os.execv(path.absolute(target:targetfile()), {})
        return true
    end)
target_end()

target("service_loop_tests")
    set_kind("binary")
    set_default(false)
    set_exceptions("cxx")
    add_deps("service")
    add_files("loop-tests.cc")
    add_tests("recovery", {group = "service-release", timeout = 15})
    on_test(function (target)
        os.execv(path.absolute(target:targetfile()), {})
        return true
    end)
target_end()
