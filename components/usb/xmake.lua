local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_usb")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
end

includes("options.lua")

local target_os = get_config("target_os")
local function targets(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

local darwin = targets("macosx")
local linux = targets("linux", "android")
local webusb = targets("wasm", "emscripten")
local windows = targets("windows", "mingw")
local supported = darwin or linux or webusb or windows
local backend = get_config("usb_backend") or "auto"

target("usb")
    set_kind("static")
    set_basename("xos_usb")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../..", {public = true})
    add_files("context.cc", "device.cc", "device-handle.cc", "device-inventory.cc",
        "device-snapshot.cc", "error.cc",
        "string-descriptor.cc", "system-support.cc", "backend/connection.cc", "backend/descriptor.cc")
    add_headerfiles("(configuration.h)", "(context.h)", "(control-request.h)", "(device-handle.h)",
        "(device-info.h)", "(device-inventory.h)", "(device-snapshot.h)", "(device-strings.h)", "(device.h)", "(endpoint.h)", "(error.h)",
        "(interface-setting.h)", "(speed.h)", "(system-support.h)", "(usb.h)",
        {prefixdir = "components/usb"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})

    if backend == "native" and not supported then
        on_load(function ()
            raise("USB host access has no native backend for this target")
        end)
    end

    if backend == "none" or not darwin then
        add_files("backend/no-discovery-watch.cc")
    end

    if backend == "none" or not supported then
        add_files("backend/unsupported.cc")
    elseif darwin then
        add_files("backend/macos-connection.cc", "backend/macos-discovery.cc",
            "backend/macos-discovery-watch.cc")
        add_frameworks("IOKit", "CoreFoundation", {public = true})
    elseif linux then
        add_files("backend/linux-connection.cc", "backend/linux-discovery.cc")
    elseif webusb then
        add_files("backend/webusb-connection.cc", "backend/webusb-discovery.cc")
        add_ldflags("--bind", "-sASYNCIFY", {public = true, force = true})
    elseif windows then
        add_files("backend/windows-connection.cc", "backend/windows-discovery.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("setupapi", "cfgmgr32", "winusb", "ole32", "advapi32", {public = true})
    end
target_end()

if standalone then
    includes("../../benchmark/usb/xmake.lua")
end
