local wasi = is_plat("wasi") or (is_plat("cross", "wasm") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local native = has_config("net_p2p_quic") and not is_plat("wasm") and not wasi
local openssl_root = get_config("net_p2p_openssl_root")
if native and (not openssl_root or openssl_root == "") then
    add_requires("openssl3 >=3.6.0", {alias = "xos_net_p2p_openssl"})
end

target("net_p2p")
    add_headerfiles("(system-support.h)", {prefixdir = "net-p2p"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_net_p2p")
    set_languages("cxx20")
    set_exceptions(wasi and "no-cxx" or "cxx")
    if is_plat("wasm") and not wasi then
        add_ldflags("-fexceptions", {public = true, force = true})
    end
    if is_plat("android") then
        -- NDK libc++ versions that gate stop_token require this flag in consumers too.
        add_cxxflags("-fexperimental-library", {public = true, force = true})
        add_ldflags("-fexperimental-library", {public = true, force = true})
        add_shflags("-fexperimental-library", {public = true, force = true})
    end
    add_includedirs("..", {public = true})
    add_files("*.cc")
    add_headerfiles("(connection.h)", "(endpoint.h)", "(endpoint-id.h)",
        "(endpoint-options.h)", "(peer-address.h)", "(progress.h)", "(stream.h)", {prefixdir = "net-p2p"})
    if native then
        add_defines("XOS_NET_P2P_NATIVE")
        if openssl_root and openssl_root ~= "" then
            add_sysincludedirs(path.join(openssl_root, "include"))
            add_linkdirs(path.join(openssl_root, "lib"), {public = true})
            add_links(is_plat("windows") and "libssl" or "ssl",
                is_plat("windows") and "libcrypto" or "crypto", {public = true})
            if is_plat("windows", "mingw") then
                add_syslinks("advapi32", "crypt32", "user32", {public = true})
            elseif is_plat("linux", "android") then
                add_syslinks("dl", {public = true})
            end
        else
            add_packages("xos_net_p2p_openssl", {public = true})
        end
        if is_plat("windows", "mingw") then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
            add_syslinks("ws2_32", {public = true})
        elseif is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly") then
            add_syslinks("pthread", {public = true})
        end
    end
target_end()
