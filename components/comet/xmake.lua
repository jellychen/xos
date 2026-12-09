local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("comet")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("options.lua")
end

local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, get_config("target_os")))
end

local windows = targets_os("windows", "mingw")
local linux = targets_os("linux")
local apple = targets_os("macosx", "macos", "iphoneos", "ios", "appletvos", "tvos", "watchos",
                         "applexros", "xros", "visionos")
local posix = targets_os("android", "harmony", "harmonyos", "ohos", "bsd", "freebsd",
                         "netbsd", "openbsd", "dragonfly")
local native = windows or linux or apple or posix
XOS_COMET_NATIVE_TARGET = native

if windows then
    includes("backend/windows/xmake.lua")
elseif linux then
    includes("backend/linux/xmake.lua")
elseif apple or posix then
    includes("backend/posix/xmake.lua")
end

local uv_root = get_config("comet_libuv_root") or ""
local lz4_root = get_config("comet_lz4_root") or ""
local kcp_root = get_config("comet_kcp_root") or ""

if native then
    if uv_root == "" then
        add_requires("libuv >=1.48.0")
    end
    if lz4_root == "" then
        add_requires("lz4 1.10.0")
    end
    if kcp_root == "" then
        includes("backend/kcp/xmake.lua")
        add_requires("xos_comet_kcp 1.7")
    end
end

target("comet")
    set_kind("static")
    set_basename("xos_comet")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(comet.h)", "(endpoint.h)", "(error.h)", "(event.h)", "(system-support.h)",
                    "(transport-protocol.h)", "(state.h)", "(shard.h)", "(client/client.h)", "(client/client-options.h)",
                    "(server/server.h)", "(server/server-options.h)", "(server/push-result.h)", {prefixdir = "comet"})
    add_headerfiles("../../common/(types/system-support.h)", {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/comet"})
    add_files("error.cc", "system-support.cc")

    if native then
        set_exceptions("cxx")
        add_defines("XOS_COMET_NATIVE")
        add_files("engine.cc", "client/*.cc", "server/*.cc", "backend/credential-store.cc",
                  "backend/uv/*.cc", "backend/tcp/*.cc",
                  "backend/kcp/*.cc", "protocol/*.cc", "../../common/timer/timer-wheel.cc")
        if windows then
            add_rules("xos.comet.windows")
        elseif linux then
            add_rules("xos.comet.linux")
        else
            add_rules("xos.comet.posix")
        end
        if uv_root == "" then
            add_packages("libuv", {public = true})
        else
            add_sysincludedirs(path.join(uv_root, "include"))
            add_linkdirs(path.join(uv_root, "lib"), {public = true})
            add_links(targets_os("windows") and "uv_a" or "uv", {public = true})
        end
        if lz4_root == "" then
            add_packages("lz4", {public = true})
        else
            add_sysincludedirs(path.join(lz4_root, "include"))
            add_linkdirs(path.join(lz4_root, "lib"), {public = true})
            add_links("lz4", {public = true})
        end
        if kcp_root == "" then
            add_packages("xos_comet_kcp", {public = true})
        else
            add_sysincludedirs(path.join(kcp_root, "include"))
            add_linkdirs(path.join(kcp_root, "lib"), {public = true})
            add_links("kcp", {public = true})
        end
    else
        add_files("backend/unsupported/unsupported.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/comet/xmake.lua")
end
