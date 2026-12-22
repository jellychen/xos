local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("usb")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the operating system for a generic cross compiler")
    option_end()
end

includes("options.lua")

includes("../../common/platform.lua")

local system = xos_common_platform(get_config("plat") or os.host(),
    get_config("target_os"), get_config("toolchain")).system
if is_plat("cross") and (get_config("target_os") or ""):lower() == "wasm" and system ~= "wasi" then
    system = "emscripten"
end
local backends = {
    macos = "macos", linux = "linux", android = "linux",
    emscripten = "webusb", windows = "windows"
}
local native = backends[system]
local mode = get_config("usb_backend") or "auto"
local backend = mode ~= "none" and native or "unsupported"

target("usb")
    set_kind("static")
    if is_plat("windows") then
        add_cxxflags("/utf-8", {tools = "cl", public = true})
    end
    set_languages("cxx20")
    if standalone then
        before_build(function (target)
            -- Top-level sources may write dependency files before any backend directory exists.
            os.mkdir(target:dependir())
        end)
    end
    if system == "wasi" then
        -- Match the WASI libc++ ABI for the public inline Result accessors.
        add_cxxflags("-fno-exceptions", {force = true, public = true})
    elseif backend ~= "unsupported" then
        set_exceptions("cxx")
    end
    add_includedirs("../..", {public = true})
    add_files("context.cc", "device.cc", "device-handle.cc", "device-inventory.cc",
        "device-snapshot.cc", "error.cc", "backend/discovery.cc",
        "string-descriptor.cc", "system-support.cc", "backend/connection.cc", "backend/descriptor.cc")
    add_headerfiles("(configuration.h)", "(context.h)", "(control-request.h)", "(device-handle.h)",
        "(device-info.h)", "(device-inventory.h)", "(device-snapshot.h)", "(device-strings.h)", "(device.h)", "(endpoint.h)", "(error.h)",
        "(interface-setting.h)", "(speed.h)", "(system-support.h)", "(usb.h)",
        {prefixdir = "components/usb"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})

    if mode == "native" and not native then
        on_load(function ()
            raise("USB host access has no native backend for this target")
        end)
    end

    if backend ~= "macos" then
        add_files("backend/no-discovery-watch.cc")
    end

    if backend == "unsupported" then
        add_files("backend/unsupported.cc")
    elseif backend == "macos" then
        add_files("backend/macos-connection.cc", "backend/macos-discovery.cc",
            "backend/macos-discovery-watch.cc")
        add_frameworks("IOKit", "CoreFoundation", {public = true})
    elseif backend == "linux" then
        add_files("backend/linux-connection.cc", "backend/linux-discovery.cc")
    elseif backend == "webusb" then
        add_files("backend/webusb-connection.cc", "backend/webusb-discovery.cc")
        add_ldflags("--bind", "-sASYNCIFY", {public = true, force = true})
    elseif backend == "windows" then
        add_files("backend/windows-connection.cc", "backend/windows-discovery.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("setupapi", "cfgmgr32", "winusb", "ole32", "advapi32", {public = true})
    end
target_end()

if standalone then
    includes("../../benchmark/usb/xmake.lua")
end
