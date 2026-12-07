local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("xos_usb")
    set_version("0.1.0")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
end

includes("options.lua")

local sdk = get_config("usb_sdk")
local has_sdk = sdk and sdk ~= ""
local backend = get_config("usb_backend") or "auto"
local packaged = is_plat("macosx", "windows", "mingw", "linux", "android", "wasm")
local native = backend ~= "none" and (has_sdk or packaged or backend == "libusb")
local target_os = get_config("target_os")

if native and not has_sdk and packaged then
    add_requires("libusb 1.0.30", {
        alias = "xos_usb_libusb",
        configs = {shared = not is_plat("wasm")}
    })
end

target("usb")
    set_kind("static")
    set_basename("xos_usb")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../..", {public = true})
    add_files("context.cc", "device.cc", "device-handle.cc", "error.cc", "system-support.cc")
    add_headerfiles("(context.h)", "(control-request.h)", "(device-handle.h)", "(device-info.h)",
        "(device.h)", "(endpoint.h)", "(error.h)", "(native.h)", "(system-support.h)", "(usb.h)",
        {prefixdir = "components/usb"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})

    if native then
        add_defines("XOS_USB_HAS_LIBUSB", {public = true})
        if has_sdk then
            add_includedirs(path.join(sdk, "include", "libusb-1.0"), path.join(sdk, "include"),
                {public = true})
            add_linkdirs(path.join(sdk, "lib"), {public = true})
            if is_plat("windows") or target_os == "windows" then
                add_links("libusb-1.0", {public = true})
            else
                add_links("usb-1.0", {public = true})
            end
            if is_plat("macosx") or target_os == "macosx" then
                add_frameworks("IOKit", "CoreFoundation", "Security", {public = true})
                add_syslinks("objc", {public = true})
            elseif is_plat("linux") or target_os == "linux" then
                add_syslinks("pthread", {public = true})
            elseif is_plat("android") or target_os == "android" then
                add_syslinks("log", {public = true})
            elseif is_plat("solaris") or target_os == "solaris" then
                add_syslinks("devinfo", "pthread", {public = true})
            elseif is_plat("haiku") or target_os == "haiku" then
                add_syslinks("be", {public = true})
            elseif is_plat("wasm") or target_os == "emscripten" then
                add_ldflags("--bind", "-sASYNCIFY", {public = true, force = true})
            end
        elseif packaged then
            add_packages("xos_usb_libusb", {public = true})
            if is_plat("wasm") then
                add_ldflags("--bind", "-sASYNCIFY", {public = true, force = true})
            end
        else
            on_load(function ()
                raise("USB: provide a libusb 1.0.30 target SDK with --usb_sdk=/path/to/sdk")
            end)
        end
    end
target_end()

if standalone then
    includes("../../benchmark/usb/xmake.lua")
end
