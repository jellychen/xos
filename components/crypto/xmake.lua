local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_crypto")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
end

if standalone then
    option("crypto_openssl_root")
        set_default("")
        set_showmenu(true)
        set_description("Use a target OpenSSL 3.6+ SDK with include and lib directories")
    option_end()
end

includes("xmake.config.lua")

local use = CRYPTO_ALGORITHMS
local configdir = "$(builddir)/$(plat)/$(arch)/$(mode)/crypto-include"
local openssl_root = get_config("crypto_openssl_root")
if not openssl_root or openssl_root == "" then
    add_requires("openssl3 >=3.6.0", {alias = "xos_crypto_openssl"})
end

target("crypto")
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_crypto")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("..", {public = true})
    add_headerfiles("(*.h)|key-access.h|openssl-support.h", {prefixdir = "crypto"})
    set_configdir(configdir)
    add_configfiles("crypto-features.h.in", {prefixdir = "crypto"})
    add_headerfiles(configdir .. "/(crypto/crypto-features.h)")
    add_includedirs(configdir .. "/crypto", {public = true})
    for name, enabled in pairs(use) do
        set_configvar("XOS_CRYPTO_HAS_" .. name:upper(), enabled and 1 or 0)
    end

    add_files("certificate.cc", "constants.cc", "jwk.cc", "key-object.cc", "key-pair.cc",
        "openssl-support.cc", "pkcs12.cc", "provider.cc", "random.cc", "system-support.cc",
        "x509-certificate.cc")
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
    if openssl_root and openssl_root ~= "" then
        add_includedirs(path.join(openssl_root, "include"))
        add_linkdirs(path.join(openssl_root, "lib"), {public = true})
        add_links(is_plat("windows") and "libcrypto" or "crypto", {public = true})
        if is_plat("windows", "mingw") then
            add_syslinks("ws2_32", "advapi32", "crypt32", "user32", {public = true})
        elseif is_plat("linux", "android") then
            add_syslinks("dl", {public = true})
        end
    else
        add_packages("xos_crypto_openssl")
    end
target_end()

if standalone then
    includes("../../benchmark/crypto/xmake.lua")
end
