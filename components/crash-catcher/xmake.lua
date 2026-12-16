if os.projectdir() == os.scriptdir() then
    set_project("crash-catcher")
end

includes("../../common/platform.lua")
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain")).system
local sdk = get_config("crashpad_sdk") or ""
local portable = has_config("crash_catcher_portable")
local packaged = not portable and sdk == "" and (is_plat("macosx", "linux") or
    (is_plat("windows") and is_arch("x64", "x86")))
if packaged then
    add_requires("crashpad 2025.09.18")
end

target("crash-catcher")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../..", {public = true})
    add_headerfiles("(crash-catcher.h)", {prefixdir = "components/crash-catcher"})
    if not portable and (packaged or sdk ~= "") then
        add_files("crash-catcher.cc")
        if platform == "macos" or platform == "linux" or platform == "windows" then
            after_build(function (target)
                local prefix = sdk
                if packaged then
                    prefix = target:pkg("crashpad"):installdir()
                end
                local name = platform == "windows" and "crashpad_handler.exe" or "crashpad_handler"
                os.cp(path.join(prefix, "bin", name), target:targetdir())
            end)
        end
        if packaged then
            add_packages("crashpad", {public = true})
        else
            add_includedirs(path.join(sdk, "include/crashpad"), path.join(sdk, "include/crashpad/mini_chromium"))
            add_linkdirs(path.join(sdk, "lib"), {public = true})
            add_links("crashpad_client", {public = true})
            if platform == "ios" then
                add_links("crashpad_minidump", "crashpad_snapshot", {public = true})
            end
            add_links("crashpad_util", "mini_chromium", {public = true})
        end
        if platform == "macos" then
            add_frameworks("CoreFoundation", "Foundation", "IOKit", "Security", {public = true})
            add_syslinks("bsm", {public = true})
        elseif platform == "windows" then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
            add_syslinks("rpcrt4", "user32", "version", "winhttp", "advapi32", {public = true})
        elseif platform == "linux" then
            add_syslinks("pthread", "dl", {public = true})
        elseif platform == "ios" then
            add_defines("CRASH_CATCHER_IOS")
            add_links("crashpad_mpack", {public = true})
            add_syslinks("z", {public = true})
            add_frameworks("Foundation", "UIKit", "CoreFoundation", "Security", "CoreGraphics", "CoreText", {public = true})
        elseif platform == "android" then
            add_defines("CRASH_CATCHER_ANDROID")
            add_syslinks("log", "dl", {public = true})
        end
    else
        add_files("portable.cc")
    end
target_end()
