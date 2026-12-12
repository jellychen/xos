local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("comet")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../../common/build-options.lua")
    includes("options.lua")
end

includes("../../common/platform.lua")
includes("targets.lua")
local plat = get_config("plat") or os.host()
local build = xos_comet_target(xos_common_platform, plat, get_config("target_os"),
    get_config("toolchain"), has_config("comet_stub"), get_config("ndk_sdkver"))
local windows = build.system == "windows"
local packages, sdk = {}, {}
local available = build.candidate

-- A supplied prefix must contain the target library as well as the header.
-- Never let a missing file in that prefix silently pick up a host installation.
local function dependency(name, requirement, header, link)
    local root = get_config("comet_" .. name .. "_root") or ""
    if root == "" and build.managed then
        table.insert(packages, requirement)
        return
    end
    if root ~= "" then
        local dir = path.join(root, "lib")
        if windows and name == "libuv" then
            if os.isfile(path.join(dir, "libuv.lib")) then
                link = "libuv"
            elseif os.isfile(path.join(dir, "uv_a.lib")) then
                link = "uv_a"
            else
                link = "uv"
            end
        end
        if not os.isfile(path.join(root, "include", header)) or
            not (os.isfile(path.join(dir, link .. ".lib")) or
                 os.isfile(path.join(dir, "lib" .. link .. ".a")) or
                 os.isfile(path.join(dir, "lib" .. link .. ".so")) or
                 os.isfile(path.join(dir, "lib" .. link .. ".dylib"))) then
            available = false
        end
    end
    table.insert(sdk, {name = name, root = root, link = link})
end

if build.candidate then
    dependency("libuv", "libuv >=1.48.0", "uv.h", windows and plat ~= "mingw" and "libuv" or "uv")
    dependency("lz4", "lz4 1.10.0", "lz4.h", "lz4")
    dependency("kcp", "xos_comet_kcp 1.7", "ikcp.h", "kcp")
end

local function add_sdk(public)
    for _, dep in ipairs(sdk) do
        if dep.root ~= "" then
            add_includedirs(path.join(dep.root, "include"))
            add_linkdirs(path.join(dep.root, "lib"), {public = public})
        end
        add_links(dep.link, {public = public})
    end
    for _, link in ipairs(build.links) do
        add_syslinks(link, {public = public})
    end
    if windows then
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
    elseif build.system == "haiku" then
        add_defines("_BSD_SOURCE")
    end
end

-- Compile and link with the target toolchain without executing cross-built code.
if available and #sdk > 0 then
    option("comet_has_sdk")
        set_showmenu(false)
        set_languages("cxx20")
        add_sdk(false)
        for _, dep in ipairs(sdk) do
            add_defines("XOS_CHECK_" .. dep.name:upper())
        end
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(path.join(os.scriptdir(), "backend-check.cc.in"))
            option:enable(check_cxxsnippets(source, {target = option}))
        end)
    option_end()
    available = has_config("comet_has_sdk")
end

local native = available
if available then
    for _, requirement in ipairs(packages) do
        local name = requirement:match("^%S+")
        if name == "xos_comet_kcp" then
            includes("backend/kcp/xmake.lua")
        end
        add_requires(requirement, {optional = true})
        native = native and has_package(name)
    end
end
build.native = native
XOS_COMET_BUILD = build

target("comet")
    if standalone then
        before_build(function (target)
            -- Root-level sources need the dependency directory before the first parallel build.
            os.mkdir(target:dependir())
        end)
    end
    set_kind("static")
    set_basename("xos_comet")
    set_languages("cxx20")
    set_exceptions(native and "cxx" or "no-cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(comet.h)", "(endpoint.h)", "(error.h)", "(event.h)", "(system-support.h)",
                    "(transport-protocol.h)", "(state.h)", "(shard.h)", "(client/client.h)", "(client/client-options.h)",
                    "(server/server.h)", "(server/server-options.h)", "(server/push-result.h)", {prefixdir = "comet"})
    add_headerfiles("../../common/(types/system-support.h)", {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/comet"})
    add_files("error.cc", "system-support.cc")

    if native then
        add_defines("XOS_COMET_NATIVE")
        add_files("engine.cc", "client/*.cc", "server/*.cc", "backend/credential-store.cc",
                  "backend/uv/*.cc", "backend/tcp/*.cc",
                  "backend/kcp/*.cc", "protocol/*.cc", "../../common/timer/timer-wheel.cc")
        add_sdk(true)
        for _, requirement in ipairs(packages) do
            add_packages(requirement:match("^%S+"), {public = true})
        end
    else
        add_files("backend/unsupported/unsupported.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/comet/xmake.lua")
end
