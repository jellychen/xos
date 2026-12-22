local native_downloads = NET_TARGET.native
local use = NET_ENABLED

if is_plat("windows") then
    add_cxxflags("/utf-8", {tools = "cl"})
end

target("net_support_test")
    set_kind("binary")
    set_default(false)
    add_deps("net")
    add_files("tests/system-support-test.cc")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if NET_TARGET.query_only then
        add_defines("NXR_NET_TEST_UNSUPPORTED")
    elseif NET_TARGET.managed and not native_downloads and (get_config("libcurl_root") or "") == "" then
        add_defines("NXR_NET_TEST_MANAGED")
    end
    add_tests("system_support")
target_end()

if NET_TARGET.query_only then
    return
end

if use.http and use.ping and is_plat("macosx", "linux", "windows", "mingw", "bsd", "android",
    "iphoneos", "watchos", "appletvos", "applexros", "harmony") then
    target("net_http_api_test")
        set_kind("binary")
        set_default(false)
        add_deps("net")
        add_files("tests/http-api-test.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        elseif is_plat("macosx", "linux", "windows", "mingw", "bsd") then
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "http-server.py"),
                                 path.absolute(target:targetfile()), "--requests-only"})
            end)
        end
    target_end()
end

if use.http and is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    local examples = {{"net_quickstart", "http-get.cc"}, {"net_json_quickstart", "http-json.cc"}}
    for _, example in ipairs(examples) do
        target(example[1])
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files(path.join("examples", example[2]))
            on_run(function (target)
                import("core.base.option")
                local args = option.get("arguments") or {}
                if args[1] == "--" then
                    table.remove(args, 1)
                end
                local binary = path.absolute(target:targetfile())
                if #args > 0 then
                    os.execv(binary, args)
                else
                    local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                    local fixture = {path.join(target:scriptdir(), "tests", "quickstart.py"), binary}
                    if target:name() == "net_json_quickstart" then
                        table.insert(fixture, "--json")
                    end
                    os.execv(python, fixture)
                end
            end)
        target_end()
    end
end

if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    if use.ssdp then
        target("net_ssdp_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/ssdp-test.cc")
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "ssdp-server.py"),
                                 path.absolute(target:targetfile())})
            end)
        target_end()
    end

    target("net_stop_token_test")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        add_defines("NXR_NET_PORTABLE_STOP_TOKEN")
        add_includedirs("../..")
        add_files("tests/stop-token-test.cc")
        if is_plat("linux", "bsd") then
            add_syslinks("pthread")
        end
        add_tests("portable_cancellation")
    target_end()
end

if native_downloads then
    if use.http and is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
        target("net_download_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/http-download-smoke-test.cc")
            if is_plat("macosx") then
                on_run(function (target)
                    local python = os.getenv("NET_TEST_PYTHON") or "python3"
                    os.execv(python, {path.join(target:scriptdir(), "tests", "http-server.py"),
                                     path.absolute(target:targetfile()), "--downloads-only"})
                end)
            end
        target_end()
    end
    return
end

local libcurl_root = get_config("libcurl_root")
local has_libcurl_root = libcurl_root and libcurl_root ~= ""
local cares_root = get_config("cares_root")
local full = has_config("net_full")
local production = full or has_config("net_production")
local secure_transfer_suite = use.sftp and use.ssh and use.smb
local transport_suite = use.ftp and use.mqtt and use.dhcp and use.ntp and use.snmp
local packet_mail_suite = use.arp and use.icmp and use.smtp and use.imap and use.pop3
local http_suite = use.http and use.dns and use.websocket

if use.http and is_plat("macosx", "linux", "windows", "mingw", "bsd", "android", "iphoneos",
    "appletvos", "applexros", "harmony") then
    target("net_download_test")
        set_kind("binary")
        set_default(false)
        add_deps("net")
        add_files("tests/http-download-smoke-test.cc")
        if is_plat("android") then
            set_runtimes("c++_shared")
        elseif is_plat("macosx", "linux", "windows", "mingw", "bsd") then
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "http-server.py"),
                                 path.absolute(target:targetfile()), "--downloads-only"})
            end)
        end
    target_end()
end

if is_plat("android") and NET_CURL_ENABLED then
    if not has_libcurl_root or (cares_root and cares_root ~= "") then
        target("net_android_jni_link_test")
            set_kind("shared")
            set_default(false)
            set_runtimes("c++_shared")
            add_deps("net")
            add_files("tests/android-jni-link-test.cc")
            add_shflags("-Wl,--no-undefined")
        target_end()
    end
end

if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    if secure_transfer_suite then
        target("net_secure_transfer_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/secure-transfer-test.cc")
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "secure-transfer-server.py"),
                                 path.absolute(target:targetfile())})
            end)
        target_end()
    end

    if transport_suite then
        target("net_transport_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/transport-test.cc")
            if is_plat("macosx") then
                add_syslinks("proc")
            end
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "transport-server.py"),
                                 path.absolute(target:targetfile())})
            end)
        target_end()
    end

    if packet_mail_suite then
        target("net_protocol_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/protocol-test.cc")
            if use.capture then
                add_defines("NXR_NET_TEST_CAPTURE")
                if has_libcurl_root then
                    add_sysincludedirs(path.join(libcurl_root, "include"))
                end
            end
            if not has_libcurl_root then
                add_defines("NXR_NET_TEST_IMAP_STARTTLS_LOGIN")
            end
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "protocol-server.py"),
                                 path.absolute(target:targetfile())})
            end)
        target_end()
    end

    if http_suite then
        target("net_http_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/http-client-test.cc")
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "http-server.py"),
                                 path.absolute(target:targetfile())})
            end)
        target_end()
    end

    if use.http and use.websocket then
        target("net_load_test")
            set_kind("binary")
            set_default(false)
            add_deps("net")
            add_files("tests/load-test.cc")
            on_run(function (target)
                local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                os.execv(python, {path.join(target:scriptdir(), "tests", "load-server.py"),
                                  path.absolute(target:targetfile())})
            end)
        target_end()
    end

    if use.ping and http_suite and packet_mail_suite and transport_suite then
        local checks = {"net_check"}
        if production and secure_transfer_suite and use.capture and use.ssdp then
            table.insert(checks, "net_release_verify")
        end
        for _, check in ipairs(checks) do
            local suites = {"net_http_test", "net_protocol_test", "net_transport_test"}
            if check == "net_release_verify" then
                table.insert(suites, "net_secure_transfer_test")
            end
            target(check)
                set_kind("phony")
                set_default(false)
                add_deps("net_support_test", "net_http_api_test", table.unpack(suites))
                if check == "net_release_verify" then
                    add_deps("net_download_test")
                end
                if use.ssdp then
                    add_deps("net_ssdp_test")
                end
                set_values("net.verification_suites", table.unpack(suites))
                on_run(function (target)
                    os.execv(path.absolute(target:dep("net_support_test"):targetfile()), {})
                    local python = os.getenv("NET_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
                    local args = {path.join(target:scriptdir(), "tests", "release-verify.py"),
                                  "--http-api", path.absolute(target:dep("net_http_api_test"):targetfile())}
                    if target:name() == "net_check" then
                        table.insert(args, "--core")
                    end
                    local downloads = target:dep("net_download_test")
                    if downloads then
                        table.insert(args, "--downloads")
                        table.insert(args, path.absolute(downloads:targetfile()))
                    end
                    local ssdp = target:dep("net_ssdp_test")
                    if ssdp then
                        table.insert(args, "--ssdp")
                        table.insert(args, path.absolute(ssdp:targetfile()))
                    end
                    for _, name in ipairs(target:values("net.verification_suites")) do
                        table.insert(args, path.absolute(target:dep(name):targetfile()))
                    end
                    os.execv(python, args)
                end)
            target_end()
        end
    end
end

if use.http and use.websocket and is_plat("macosx") then
    target("net_resource_test")
        set_kind("binary")
        set_default(false)
        add_deps("net")
        add_files("tests/resource-test.cc")
        add_syslinks("proc")
        on_run(function (target)
            local python = os.getenv("NET_TEST_PYTHON") or "python3"
            os.execv(python, {path.join(target:scriptdir(), "tests", "load-server.py"),
                                 path.absolute(target:targetfile()), "--resources"})
        end)
    target_end()
end
