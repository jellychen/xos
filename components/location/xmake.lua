local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_location")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system for a generic cross compiler")
    option_end()
end

local function targets(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, get_config("target_os")))
end

local wasi = targets("wasi") or table.contains(table.wrap(get_config("toolchain")), "wasi")
local unix = targets("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris",
    "illumos", "haiku", "aix", "hurd")

target("location")
    set_kind("static")
    set_basename("xos_location")
    set_languages("cxx20")
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_files("*.cc", "backend/backend.cc")
    add_headerfiles("(cancellation.h)", "(error.h)", "(location.h)", "(location-status.h)",
        "(nmea.h)", "(position.h)", "(position-feed.h)", "(position-future.h)",
        "(request-future.h)", "(request-options.h)", "(system-support.h)",
        {prefixdir = "components/location"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
    if wasi then
        add_files("backend/generic/position.cc")
    elseif targets("macosx", "macos", "iphoneos", "ios", "appletvos", "tvos", "watchos",
                   "applexros", "xros", "visionos") then
        add_defines("XOS_LOCATION_NATIVE")
        add_files("backend/apple/*.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("CoreLocation", "Foundation", "CoreFoundation", {public = true})
        add_headerfiles("(backend/apple/permission.h)", {prefixdir = "components/location"})
    elseif targets("windows", "mingw") then
        add_defines("XOS_LOCATION_WINDOWS", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_files("backend/windows/*.cc")
        add_syslinks("ole32", {public = true})
        if is_plat("windows") then
            add_syslinks("runtimeobject", {public = true})
        end
    elseif targets("android") then
        add_defines("XOS_LOCATION_NATIVE")
        add_files("backend/android/position.cc")
    elseif targets("harmony", "harmonyos", "ohos") then
        add_defines("XOS_LOCATION_HARMONY")
        add_files("backend/harmony/position.cc")
        add_syslinks("dl", {public = true})
    elseif targets("wasm", "emscripten") then
        add_files("backend/web/position.cc")
    elseif unix then
        add_syslinks("pthread", {public = true})
        on_load(function (target)
            local gio
            if not target:is_cross() or os.getenv("PKG_CONFIG_SYSROOT_DIR") then
                local find_package = import("lib.detect.find_package")
                gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
            end
            if gio then
                target:add("files", path.join(target:scriptdir(), "backend/linux/position.cc"))
                target:add("defines", "XOS_LOCATION_NATIVE")
                target:add("sysincludedirs", gio.sysincludedirs or gio.includedirs or {}, {public = true})
                target:add("linkdirs", gio.linkdirs or {}, {public = true})
                target:add("links", gio.links or {}, {public = true})
            else
                target:add("files", path.join(target:scriptdir(), "backend/generic/position.cc"))
            end
        end)
    else
        add_files("backend/generic/position.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/location/xmake.lua")
end
