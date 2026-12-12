local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_net_p2p")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("net_p2p_quic")
        set_default(true)
        set_showmenu(true)
        set_description("Build the native QUIC backend when available")
    option_end()
    option("net_p2p_openssl_root")
        set_default("")
        set_showmenu(true)
        set_description("Target OpenSSL 3.6+ SDK with QUIC and raw public keys")
    option_end()
    includes("../../common/platform.lua")
end

includes("targets.lua")
local plat = get_config("plat") or os.host()
local platform = xos_common_platform(plat, get_config("target_os"), get_config("toolchain"))
local openssl_root = get_config("net_p2p_openssl_root") or ""
XOS_NET_P2P_TARGET = xos_net_p2p_target(plat, platform, has_config("net_p2p_quic"), openssl_root ~= "")
local profile = XOS_NET_P2P_TARGET
local native = profile.native
local libdir
local extensions = {".a", ".so"}
if is_plat("windows") then
    extensions = {".lib"}
elseif platform.windows or profile.system == "cygwin" then
    extensions = {".dll.a", ".a", ".lib"}
elseif platform.apple then
    extensions = {".a", ".dylib"}
end
local function has_library(dir, name)
    for _, extension in ipairs(extensions) do
        if os.isfile(path.join(dir, "lib" .. name .. extension)) then
            return true
        end
    end
    return false
end
if profile.managed then
    add_requires("openssl3 >=3.6.0", {alias = "xos_net_p2p_openssl", optional = true})
    native = has_package("xos_net_p2p_openssl")
elseif native then
    -- Do not silently resolve an incomplete cross SDK against the host libraries.
    for _, dir in ipairs({"lib", "lib64"}) do
        local base = path.join(openssl_root, dir)
        if has_library(base, "ssl") and has_library(base, "crypto") then
            libdir = base
            break
        end
    end
    native = libdir ~= nil
    for _, header in ipairs({"opensslv.h", "opensslconf.h", "quic.h", "ssl.h", "err.h", "sslerr.h"}) do
        native = native and os.isfile(path.join(openssl_root, "include", "openssl", header))
    end
end
profile.available = native or false

target("net_p2p")
    if standalone then
        before_build(function (target)
            -- Top-level source files have no intermediate dependency directory.
            os.mkdir(target:dependir())
        end)
    end
    set_kind("static")
    set_basename("xos_net_p2p")
    set_languages("cxx20")
    set_exceptions(profile.system == "wasi" and "no-cxx" or "cxx")
    add_includedirs("../..", "..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_headerfiles("../../common/thread/(stop-*.h)", {prefixdir = "common/thread"})
    add_headerfiles("(system-support.h)", "(connection.h)", "(endpoint.h)", "(endpoint-id.h)",
        "(endpoint-options.h)", "(peer-address.h)", "(progress.h)", "(stream.h)", "(stop-token.h)",
        {prefixdir = "net-p2p"})
    add_files("bind.cc", "endpoint-id.cc", "system-support.cc", "unsupported.cc")
    if profile.system == "wasi" then
        add_cxxflags("-fno-exceptions", {public = true, force = true})
    elseif profile.system == "emscripten" then
        add_cxxflags("-fexceptions", {public = true, force = true})
        add_ldflags("-fexceptions", {public = true, force = true})
    elseif profile.system == "android" or profile.system == "harmony" then
        add_cxflags("-fPIC")
    end
    if is_plat("android") then
        -- Preserve the standard token ABI on NDKs that gate it behind this flag.
        add_cxxflags("-fexperimental-library", {public = true})
        add_ldflags("-fexperimental-library", {public = true})
        add_shflags("-fexperimental-library", {public = true})
    end
    if native then
        add_files("connection.cc", "endpoint.cc", "listener.cc", "quic.cc", "session.cc",
            "stream.cc", "wakeup.cc")
        add_defines("XOS_NET_P2P_NATIVE")
        if profile.managed then
            add_packages("xos_net_p2p_openssl", {public = true})
        else
            add_sysincludedirs(path.join(openssl_root, "include"))
            add_linkdirs(libdir, {public = true})
            add_links(is_plat("windows") and "libssl" or "ssl",
                is_plat("windows") and "libcrypto" or "crypto", {public = true})
        end
        if platform.windows then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        end
        for _, link in ipairs(profile.links) do
            add_syslinks(link, {public = true})
        end
    end
target_end()

if standalone then
    includes("../../benchmark/net-p2p/xmake.lua")
end
