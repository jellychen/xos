package("nxr_net_ssh2")
    set_homepage("https://www.libssh2.org/")
    set_description("libssh2 snapshot with the AES-GCM cleanup fix used by Net")
    set_license("BSD-3-Clause")
    -- Keep the fix without the later raw known-host key length regression.
    local revision = "dd1546700d0ed8ff7138bc1ccc288286fb3ab2b4"
    set_urls("https://github.com/libssh2/libssh2/archive/" .. revision .. ".tar.gz")
    add_versions("1.11.2-dev", "67d20d434055faef76439c6829ab253c892fcdd68d9a9c86cf5824bd8366e6eb")
    add_deps("cmake", "openssl3", "zlib")

    if is_plat("windows", "mingw") then
        add_syslinks("bcrypt", "crypt32", "ws2_32")
    end

    on_install(function (package)
        local configs = {
            "-DCRYPTO_BACKEND=OpenSSL", "-DENABLE_ZLIB_COMPRESSION=ON",
            "-DBUILD_TESTING=OFF", "-DBUILD_EXAMPLES=OFF",
            "-DBUILD_SHARED_LIBS=" .. (package:config("shared") and "ON" or "OFF"),
            "-DBUILD_STATIC_LIBS=" .. (package:config("shared") and "OFF" or "ON"),
        }
        local openssl = package:dep("openssl3")
        if not openssl:is_system() then
            table.insert(configs, "-DOPENSSL_ROOT_DIR=" .. openssl:installdir())
        end
        import("package.tools.cmake").install(package, configs)
    end)

    on_test(function (package)
        assert(package:has_cfuncs("libssh2_init", {includes = "libssh2.h"}))
    end)
package_end()

package("nxr_net_curl")
    set_homepage("https://curl.se/")
    set_description("libcurl with the protocol and TLS support required by Net")
    set_license("curl")
    set_urls("https://curl.se/download/curl-$(version).tar.bz2")
    add_urls("https://github.com/curl/curl/releases/download/curl-$(version).tar.bz2",
             {version = function (version) return version:gsub("%.", "_") .. "/curl-" .. version end})
    add_versions("8.23.0", "95b22eb32bf6d1fa6e3e9463bdb61cece3efc56d86576a9b3cbd428246a6d854")
    add_patches("8.23.0", path.join(os.scriptdir(), "patches", "curl-imap-starttls-capabilities.patch"),
                "6a0114a28633d9059b91883cf532bd0836dfc2c0827663edce87556fa0caf24a")
    add_deps("cmake", "c-ares", "nghttp2", "openssl3", "zlib", "nxr_net_ssh2 1.11.2-dev")

    if is_plat("macosx") then
        add_frameworks("CoreFoundation", "CoreServices", "Security", "SystemConfiguration")
    elseif is_plat("linux", "bsd") then
        add_syslinks("pthread")
    elseif is_plat("windows", "mingw") then
        add_syslinks("advapi32", "bcrypt", "crypt32", "iphlpapi", "normaliz", "secur32",
                     "user32", "ws2_32")
    end

    on_load(function (package)
        if not package:config("shared") then
            package:add("defines", "CURL_STATICLIB")
        end
    end)

    on_install(function (package)
        local configs = {
            "-DBUILD_CURL_EXE=OFF", "-DBUILD_TESTING=OFF", "-DBUILD_EXAMPLES=OFF",
            "-DBUILD_LIBCURL_DOCS=OFF", "-DBUILD_MISC_DOCS=OFF", "-DENABLE_CURL_MANUAL=OFF",
            "-DCURL_USE_OPENSSL=ON", "-DCURL_USE_LIBSSH2=ON", "-DENABLE_ARES=ON",
            "-DUSE_NGHTTP2=ON", "-DCURL_ZLIB=ON", "-DCURL_USE_LIBPSL=OFF",
            "-DCURL_DISABLE_WEBSOCKETS=OFF", "-DCURL_DISABLE_MQTT=OFF",
            "-DCURL_DISABLE_LDAP=ON", "-DCURL_DISABLE_LDAPS=ON",
            "-DCURL_BROTLI=OFF", "-DCURL_ZSTD=OFF", "-DUSE_LIBIDN2=OFF",
            "-DBUILD_SHARED_LIBS=" .. (package:config("shared") and "ON" or "OFF"),
            "-DBUILD_STATIC_LIBS=" .. (package:config("shared") and "OFF" or "ON"),
        }
        if package:is_plat("macosx") then
            table.insert(configs, "-DUSE_APPLE_SECTRUST=ON")
        elseif package:is_plat("windows", "mingw") then
            table.insert(configs, "-DCURL_CA_NATIVE=ON")
        end
        import("package.tools.cmake").install(package, configs)
    end)

    on_test(function (package)
        assert(package:has_cfuncs("curl_ws_recv", {includes = "curl/curl.h"}))
    end)
package_end()

package("nxr_net_smb2")
    set_homepage("https://github.com/sahlberg/libsmb2")
    set_description("libsmb2 client backend for Net")
    set_license("LGPL-2.1-or-later")
    set_urls("https://github.com/sahlberg/libsmb2/archive/refs/tags/libsmb2-$(version).tar.gz")
    add_versions("6.2", "8e1f9efc6b2e0f6546f0fe121ac0ddf4fc2f0908ae5a6bd1f185be7c9e0bcbb3")
    add_deps("cmake")
    if is_plat("windows") then
        add_syslinks("ws2_32")
    end

    on_install(function (package)
        import("package.tools.cmake").install(package, {
            "-DENABLE_EXAMPLES=OFF", "-DENABLE_LIBKRB5=OFF", "-DENABLE_GSSAPI=OFF",
            "-DBUILD_SHARED_LIBS=" .. (package:config("shared") and "ON" or "OFF"),
        })
    end)
package_end()
