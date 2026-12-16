local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("crypto")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("options.lua")
end

includes("../../common/platform.lua")
includes("targets.lua")
includes("xmake.config.lua")

local use = CRYPTO_ALGORITHMS
local configdir = "$(builddir)/$(plat)/$(arch)/$(mode)/crypto-include"
local openssl_root = get_config("crypto_openssl_root") or ""
local backend = get_config("crypto_backend") or "auto"
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local build = xos_crypto_target(platform, backend, openssl_root ~= "", is_plat("cross"))
local crypto_link = is_plat("windows") and "libcrypto" or "crypto"

if build.package then
    add_requires("openssl3 >=3.6.0", {alias = "xos_crypto_openssl", optional = backend == "auto"})
elseif build.probe then
    option("crypto_has_sdk")
        set_showmenu(false)
        set_languages("cxx20")
        if openssl_root ~= "" then
            add_includedirs(path.join(openssl_root, "include"))
            add_linkdirs(path.join(openssl_root, "lib"))
        end
        add_links(crypto_link)
        add_syslinks(table.unpack(build.links))
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(path.join(os.scriptdir(), "backend-check.cc.in"))
            local flags = {cxxflags = is_plat("windows") and "/EHsc" or "-fexceptions", defines = {}}
            for _, group in ipairs({"scrypt", "diffie_hellman", "ecdh", "prime"}) do
                if use[group] then
                    table.insert(flags.defines, "XOS_CRYPTO_PROBE_" .. group:upper())
                end
            end
            option:enable(check_cxxsnippets(source, {target = option, configs = flags}))
        end)
    option_end()
end

local native = (build.package and has_package("xos_crypto_openssl")) or
    (build.probe and has_config("crypto_has_sdk")) or false
XOS_CRYPTO_NATIVE = native
XOS_CRYPTO_SYSTEM = build.system

target("crypto")
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    -- OpenSSL provides libcrypto.
    set_basename("crypto_")
    set_languages("cxx20")
    set_exceptions(native and "cxx" or "no-cxx")
    add_includedirs("..", {public = true})
    add_headerfiles("(*.h)|key-access.h|openssl-support.h", {prefixdir = "crypto"})
    set_configdir(configdir)
    add_configfiles("crypto-features.h.in", {prefixdir = "crypto"})
    add_headerfiles(configdir .. "/(crypto/crypto-features.h)")
    add_includedirs(configdir .. "/crypto", {public = true})
    set_configvar("XOS_CRYPTO_HAS_BACKEND", native and 1 or 0)
    for name, enabled in pairs(use) do
        set_configvar("XOS_CRYPTO_HAS_" .. name:upper(), native and enabled and 1 or 0)
    end

    add_files("system-support.cc", "provider.cc")
    if native then
        add_files("certificate.cc", "constants.cc", "jwk.cc", "key-object.cc", "key-pair.cc",
            "openssl-support.cc", "pkcs12.cc", "random.cc", "x509-certificate.cc")
        local sources = {
            hash = "hash.cc",
            mac = "mac.cc",
            signature = "signature.cc",
            rsa_cipher = "rsa.cc",
            diffie_hellman = "diffie-hellman.cc",
            ecdh = "ecdh.cc",
            prime = "prime.cc",
        }
        for name, source in pairs(sources) do
            if use[name] then
                add_files(source)
            end
        end
        if use.cipher then
            add_files("cipher-context.cc", "aead.cc")
        end
        if use.mac or use.cipher then
            add_files("factories.cc")
        end
        if use.pbkdf2 or use.hkdf or use.scrypt or use.argon2 then
            add_files("kdf.cc")
        end
        if use.key_agreement or use.kem then
            add_files("encapsulation.cc")
        end
        if build.package then
            add_packages("xos_crypto_openssl")
        else
            add_options("crypto_has_sdk", {public = true})
        end
    elseif backend == "openssl" then
        on_load(function ()
            raise("Crypto requires a linkable OpenSSL 3.6+ SDK and C++20 runtime for " .. build.system)
        end)
    end
target_end()

if standalone then
    includes("../../benchmark/crypto/xmake.lua")
end
