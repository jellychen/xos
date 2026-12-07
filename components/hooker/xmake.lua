local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("nxr_hooker")
    set_xmakever("3.0.0")
    set_languages("c11", "cxx20")
    add_rules("mode.debug", "mode.release")
end

option("hooker_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build global input observation with the unsupported backend")
option_end()

local cross_os = is_plat("cross") and get_config("target_os") or nil
local macos = is_plat("macosx") or cross_os == "macos" or cross_os == "macosx"
local windows = is_plat("windows", "mingw") or cross_os == "windows" or cross_os == "mingw"
local x11 = is_plat("linux", "bsd", "solaris") or table.contains(
    {"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris"}, cross_os)

rule("nxr.hooker.x11")
    on_load(function (target)
        local find_package = import("lib.detect.find_package")
        local dependencies = {}
        -- A cross build must opt into pkg-config for its target sysroot.
        if not target:is_cross() or os.getenv("PKG_CONFIG_SYSROOT_DIR") then
            for _, name in ipairs({"xcb-record", "xcb"}) do
                local package = find_package("pkgconfig::" .. name, {system = true, external = true})
                if package then
                    table.insert(dependencies, package)
                end
            end
        end
        if #dependencies ~= 2 then
            target:add("defines", "NXR_HOOKER_X11_DEPENDENCIES_MISSING")
            return
        end
        local xkb = find_package("pkgconfig::xcb-xkb", {system = true, external = true})
        if xkb then
            table.insert(dependencies, 1, xkb)
            target:add("defines", "NXR_HOOKER_XKB")
            target:add("files", path.join(target:scriptdir(), "backend/x11-key-names.c"))
        end
        target:add("files", path.join(target:scriptdir(), "backend/session.cc"),
            path.join(target:scriptdir(), "backend/x11.cc"),
            path.join(target:scriptdir(), "backend/keys.cc"))
        target:add("defines", "NXR_HOOKER_NATIVE", "NXR_HOOKER_X11")
        target:set("exceptions", "cxx")
        target:add("syslinks", "pthread", {public = true})
        for _, package in ipairs(dependencies) do
            target:add("sysincludedirs", package.sysincludedirs or package.includedirs or {})
            target:add("linkdirs", package.linkdirs or {}, {public = true})
            target:add("links", package.links or {}, {public = true})
        end
    end)
rule_end()

target("hooker")
    set_kind("static")
    set_languages("c11", "cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(error.h)", "(event.h)", "(hooker.h)", "(key.h)", "(options.h)", "(point.h)",
        "(system-support.h)", {prefixdir = "components/hooker"})
    add_headerfiles("../../(common/types/result.h)", "../../(common/types/system-support.h)")
    add_files("hooker.cc", "system-support.cc")
    if not has_config("hooker_stub") then
        if macos then
            set_exceptions("cxx")
            add_defines("NXR_HOOKER_NATIVE")
            add_files("backend/session.cc", "backend/macos.mm", "backend/keys.cc")
            add_frameworks("CoreFoundation", "CoreGraphics", {public = true})
        elseif windows then
            set_exceptions("cxx")
            add_defines("NXR_HOOKER_NATIVE", "WIN32_LEAN_AND_MEAN", "NOMINMAX", "STRICT")
            add_files("backend/session.cc", "backend/windows.cc", "backend/keys.cc")
            add_syslinks("user32", {public = true})
        elseif x11 then
            add_rules("nxr.hooker.x11")
        end
    end
target_end()

if standalone then
    includes("../../benchmark/hooker/xmake.lua")
end
