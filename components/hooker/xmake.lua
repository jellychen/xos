local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("nxr_hooker")
    set_xmakever("3.0.0")
    set_languages("c11", "cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system for a generic cross compiler")
    option_end()
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local system = platform.system

option("hooker_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build global input observation with the unsupported backend")
option_end()

local x11 = table.contains({"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "solaris", "aix"}, system)

-- Cygwin installations may lack the optional Win32 development packages.
if system == "cygwin" and not has_config("hooker_stub") then
    option("nxr_hooker_cygwin_win32")
        set_showmenu(false)
        add_syslinks("user32")
        add_cxxsnippets("win32", [[
            #include <windows.h>
            #include <windowsx.h>
            int main() { return GetProcessWindowStation() == nullptr; }
        ]])
    option_end()
end

rule("nxr.hooker.x11")
    on_config(function (target)
        -- Xmake's pkgconfig package manager skips cross targets. Query the configured
        -- pkg-config directly, but only when a target sysroot was explicitly selected.
        local pkgconfig = import("lib.detect.pkgconfig")
        local sysroot = os.getenv("PKG_CONFIG_SYSROOT_DIR")
        if target:is_cross() and (not sysroot or sysroot == "") then
            target:add("defines", "NXR_HOOKER_X11_DEPENDENCIES_MISSING")
            return
        end

        -- Some SDKs ship libraries without .pc files. Verify the actual headers and linker
        -- inputs before adding any dependency to the public target.
        local xcb = pkgconfig.libinfo("xcb") or {}
        local function extension(name)
            local package = pkgconfig.libinfo(name) or {}
            return {
                includedirs = table.join(package.includedirs or {}, xcb.includedirs or {}),
                linkdirs = table.join(package.linkdirs or {}, xcb.linkdirs or {}),
                links = table.join(package.links or {name}, xcb.links or {"xcb"})
            }
        end
        local record = extension("xcb-record")
        record.syslinks = {"pthread"}
        if not target:check_cxxsnippets([[
            #include <poll.h>
            #include <xcb/record.h>
            #include <xcb/xcbext.h>
            int main() { return xcb_record_id.global_id; }
        ]], {configs = record}) then
            target:add("defines", "NXR_HOOKER_X11_DEPENDENCIES_MISSING")
            return
        end

        local dependencies = {record}
        local xkb = extension("xcb-xkb")
        if target:check_csnippets([[
            #include <xcb/xcbext.h>
            #include <xcb/xkb.h>
            int main(void) { return xcb_xkb_id.global_id; }
        ]], {configs = xkb}) then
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
            target:add("sysincludedirs", package.includedirs)
            target:add("linkdirs", package.linkdirs, {public = true})
            target:add("links", package.links, {public = true})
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
    if standalone then
        before_build(function (target)
            -- Portable builds have no backend subdirectory to create the dependency root.
            os.mkdir(target:dependir())
        end)
    end
    if system == "wasi" then
        set_exceptions("no-cxx")
    elseif not has_config("hooker_stub") then
        if system == "cygwin" then
            add_options("nxr_hooker_cygwin_win32")
        end
        if system == "macos" then
            set_exceptions("cxx")
            add_defines("NXR_HOOKER_NATIVE")
            add_files("backend/session.cc", "backend/macos.mm", "backend/keys.cc")
            add_frameworks("CoreFoundation", "CoreGraphics", {public = true})
        elseif platform.windows or (system == "cygwin" and has_config("nxr_hooker_cygwin_win32")) then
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
