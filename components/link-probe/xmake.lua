local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("link-probe")
    add_rules("mode.debug", "mode.release")
end

includes("../../common/platform.lua")
includes("targets.lua")

option("link_probe_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build the unsupported backend without native dependencies")
option_end()

option("link_probe_cares_root")
    set_default("")
    set_showmenu(true)
    set_description("Prefix containing c-ares 1.34.9+ headers and a static library")
option_end()

local build = xos_link_probe_target(xos_common_platform, get_config("plat") or os.host(),
    get_config("target_os"), get_config("toolchain"), has_config("link_probe_stub"),
    has_config("link_probe_has_backend"))
XOS_LINK_PROBE_BUILD = build
local platform = build.platform
local backend = build.backend

if build.probe then
    local check_file = path.join(os.scriptdir(), "backend", build.probe, "platform-check.cc.in")
    option("link_probe_has_backend")
        set_showmenu(false)
        set_languages("cxx20")
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(check_file)
            option:enable(check_cxxsnippets(source, {target = option}))
        end)
    option_end()
end

local cares_root = get_config("link_probe_cares_root")
if backend and (not cares_root or cares_root == "") then
    includes("c-ares-package.lua")
    add_requires("xos_link_probe_cares 1.34.9")
end

target("link-probe")
    set_kind("static")
    set_languages("cxx20")
    add_cxxflags("/utf-8", {tools = "cl"})
    set_exceptions(platform.system == "wasi" and "no-cxx" or "cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("(link-probe.h)", "(cancellation.h)", "(probe-future.h)",
                    "(options.h)", "(result.h)", "(hop.h)", "(sample.h)",
                    "(statistics.h)", "(system-support.h)", {prefixdir = "link-probe"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_headerfiles("../../common/thread/(stop-*.h)", {prefixdir = "common/thread"})
    add_files("link-probe.cc", "hop.cc", "system-support.cc")

    if platform.system == "android" and not is_plat("cross") then
        set_runtimes("c++_shared")
    end
    if backend and (platform.system == "android" or platform.system == "harmony") then
        add_cxflags("-fPIC")
    end

    if backend then
        add_defines("XOS_LINK_PROBE_NATIVE")
        add_files("backend/host-resolution.cc", "backend/native-loop.cc", "backend/reactor.cc",
                  "backend/socket.cc")
        if cares_root and cares_root ~= "" then
            add_sysincludedirs(path.join(cares_root, "include"))
            local libdir = path.join(cares_root, "lib")
            local archive
            if backend == "windows" then
                -- The upstream MSVC makefile calls its static archive libcares.lib.
                for _, name in ipairs({"cares_static.lib", "libcares_static.a", "libcares.lib",
                                       "cares.lib", "libcares.a"}) do
                    local candidate = path.join(libdir, name)
                    if os.isfile(candidate) then
                        archive = candidate
                        break
                    end
                end
                add_defines("CARES_STATICLIB")
            else
                archive = path.join(libdir, "libcares.a")
            end
            on_load(function (target)
                assert(archive and os.isfile(archive),
                       "link_probe_cares_root must contain a static c-ares library in lib")
                if backend == "windows" and path.extension(archive) == ".lib" then
                    -- Let the MSVC linker driver quote /LIBPATH even for prefixes with spaces.
                    target:add("linkdirs", libdir, {public = true})
                    target:add("links", path.basename(archive), {public = true})
                else
                    target:add("links", archive, {public = true})
                end
            end)
        else
            add_packages("xos_link_probe_cares", {public = true})
        end

        if backend == "windows" then
            add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX")
            add_files("backend/windows/icmp.cc")
            add_syslinks("iphlpapi", "ws2_32", "advapi32", {public = true})
        else
            if backend == "linux" then
                add_defines("XOS_LINK_PROBE_EPOLL", "XOS_LINK_PROBE_LINUX_ERROR_QUEUE")
            end
            add_files("backend/posix/*.cc", "backend/" .. backend .. "/icmp-socket.cc")
            if backend == "darwin" then
                add_syslinks("resolv", {public = true})
            end
            if platform.pthread then
                add_syslinks("pthread", {public = true})
            end
        end
    end
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/link-probe/xmake.lua")) then
    includes("../../benchmark/link-probe/xmake.lua")
end
