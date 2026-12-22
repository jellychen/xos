local version = "0.1.0"
local target_os = is_plat("cross", "wasm") and get_config("target_os") or nil
local platform_wasi = is_plat("wasi") or target_os == "wasi" or
    (is_plat("wasm", "cross") and table.contains(table.wrap(get_config("toolchain")), "wasi"))
local portable = not is_plat("windows", "mingw", "macosx", "linux", "android", "harmony",
    "iphoneos", "watchos", "appletvos", "applexros")
local function targets(...)
    return is_plat(...) or (target_os and table.contains({...}, target_os))
end
local bsd = targets("bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "dragonflybsd")
local solaris = targets("solaris", "sunos")
local haiku = targets("haiku")
local xdg = is_plat("linux") or bsd or solaris

if os.projectdir() == os.scriptdir() then
    set_project("platform")
    set_version(version)
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    -- The initial option-discovery pass has no platform yet. Keep --abseil_root visible.
    if not get_config("plat") then
        includes("../../common/abseil-package.lua")
    elseif not portable then
        includes("../../common/xmake.lua")
        includes("../../benchmark/common/xmake.lua")
    end
end

option("nxr_platform_linux_tray")
    set_default("auto")
    set_values("auto", "required", "disabled")
    set_showmenu(true)
    set_description("Linux StatusNotifier support: auto, required, or disabled")
option_end()

rule("nxr.platform.linux-tray")
    on_load(function (target)
        import("core.project.config")
        local find_package = import("lib.detect.find_package")
        local mode = config.get("nxr_platform_linux_tray") or "auto"
        assert(mode == "auto" or mode == "required" or mode == "disabled",
            "nxr_platform_linux_tray must be auto, required, or disabled")
        if mode == "disabled" then
            return
        end
        local gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
        if not gio then
            assert(mode ~= "required", "Linux tray support requires gio-2.0 for the target")
            return
        end
        local function add_desktop_library(package)
            target:add("sysincludedirs", package.sysincludedirs or {})
            target:add("linkdirs", package.linkdirs or {}, {public = true})
            target:add("links", package.links or {}, {public = true})
        end
        target:add("defines", "NXR_PLATFORM_HAS_SYSTEM_TRAY")
        add_desktop_library(gio)
        local pixbuf = find_package("pkgconfig::gdk-pixbuf-2.0", {system = true, external = true})
        if pixbuf then
            target:add("defines", "NXR_PLATFORM_HAS_TRAY_PIXBUF")
            add_desktop_library(pixbuf)
        end
    end)
rule_end()

rule("nxr.platform.linux-file-open")
    on_load(function (target)
        import("lib.detect.find_package")
        local gio = find_package("pkgconfig::gio-unix-2.0", {system = true, external = true})
        if gio then
            target:add("defines", "NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS")
            target:add("sysincludedirs", gio.sysincludedirs or {})
            target:add("linkdirs", gio.linkdirs or {}, {public = true})
            target:add("links", gio.links or {}, {public = true})
        end
    end)
rule_end()

rule("nxr.platform.sdk")
    before_build(function (target)
        -- A cached top-level source can save its dependencies before other sources create this directory.
        os.mkdir(target:dependir())
    end)
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("libraries") == false then
            return
        end

        local common = target:dep("common")
        local libdir = target:libdir()
        local common_library = ""
        if common and target:is_static() then
            common_library = path.filename(common:targetfile())
            os.vcp(common:targetfile(), path.join(libdir, common_library))
        end
        if option.get("headers") == false then
            return
        end

        local function link_interface(key)
            local values = table.wrap(target:get(key, {interface = true}))
            if common and target:is_static() then
                values = table.join(values, table.wrap(common:get(key, {interface = true})))
            end
            return table.concat(table.unique(values), ";")
        end

        local desktop_packages = {}
        local defines = table.wrap(target:get("defines"))
        if target:is_plat("linux") and table.contains(defines, "NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS") then
            table.insert(desktop_packages, "gio-unix-2.0")
        end
        if target:is_plat("linux") and table.contains(defines, "NXR_PLATFORM_HAS_SYSTEM_TRAY") then
            table.insert(desktop_packages, "gio-2.0")
            if table.contains(defines, "NXR_PLATFORM_HAS_TRAY_PIXBUF") then
                table.insert(desktop_packages, "gdk-pixbuf-2.0")
            end
        end
        local cmakedir = path.join(libdir, "cmake", "NXRPlatform")
        local version_parts = target:get("version"):split("%.")
        local fields = {
            VERSION = target:get("version"),
            VERSION_MAJOR = version_parts[1],
            VERSION_MINOR = version_parts[2],
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            PLATFORM_LIBRARY = path.filename(target:targetfile()),
            COMMON_LIBRARY = common_library,
            SYSTEM_LIBRARIES = link_interface("syslinks"),
            FRAMEWORKS = link_interface("frameworks"),
            DESKTOP_PACKAGES = table.concat(desktop_packages, ";"),
            LIBRARY_KIND = target:is_shared() and "SHARED" or "STATIC",
            WASI_NO_EXCEPTIONS = platform_wasi and "TRUE" or "FALSE"
        }
        os.mkdir(cmakedir)
        for _, name in ipairs({"NXRPlatformConfig.cmake", "NXRPlatformConfigVersion.cmake"}) do
            local template = path.join(target:scriptdir(), "cmake", name .. ".in")
            local content = io.readfile(template):gsub("@([A-Z_]+)@", fields)
            io.writefile(path.join(cmakedir, name), content)
        end
    end)
    after_uninstall(function (target)
        if target:installdir() then
            local cmakedir = path.join(target:libdir(), "cmake", "NXRPlatform")
            os.tryrm(path.join(cmakedir, "NXRPlatformConfig.cmake"))
            os.tryrm(path.join(cmakedir, "NXRPlatformConfigVersion.cmake"))
        end
    end)
rule_end()

target("platform")
    set_version(version)
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "platform"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind((XOS_POCKET_SHARED or is_plat("android")) and "shared" or "static")
    set_languages("cxx20")
    if portable then
        -- Standalone fallback targets only need the two validators, not Common's event loop.
        add_defines("NXR_PLATFORM_PORTABLE")
        add_files("../../common/files/file-path-validation.cc", "../../common/strings/utf8.cc")
        if platform_wasi then
            add_cxxflags("-fno-exceptions", {public = true})
        elseif target_os == "generic" then
            add_defines("NXR_PLATFORM_GENERIC_ONLY")
        elseif bsd then
            add_defines("NXR_PLATFORM_BSD")
            add_syslinks("pthread", {public = true})
        elseif solaris then
            add_defines("__EXTENSIONS__", "_POSIX_PTHREAD_SEMANTICS")
            add_syslinks("socket", "nsl", "pthread", {public = true})
        elseif haiku then
            add_defines("NXR_PLATFORM_HAIKU")
            add_files("backend/impls/haiku/directories.cc")
            add_syslinks("be", "network", {public = true})
        elseif targets("aix") then
            add_defines("_ALL_SOURCE", "_THREAD_SAFE")
            add_syslinks("pthread", {public = true})
        elseif targets("cygwin", "msys") then
            add_syslinks("pthread", {public = true})
        end
    else
        add_deps("common")
        add_files("backend/status-signals.cc")
    end
    add_rules("nxr.platform.sdk")
    add_includedirs("..", {public = true})
    add_headerfiles("(adapter.h)", "(backend/api.h)", "(backend/backend.h)", "(backend/result.h)", "(backend/status.h)", "(backend/status/*.h)", "(backend/system/*.h)", "(backend/schedule.h)", "(backend/schedule/*.h)", "(backend/desktop/*.h)",
        "(backend/files/file-event.h)", "(backend/files/file-watch-options.h)", "(backend/files/file-watch-subscription.h)", {prefixdir = "platform"})
    add_files("backend/backend.cc", "backend/status.cc", "backend/status/status-subscription.cc", "backend/schedule.cc", "backend/desktop-internal.cc", "backend/desktop-shortcut.cc",
        "backend/desktop/global-shortcut-subscription.cc", "backend/desktop/global-input-subscription.cc", "backend/desktop/tray-item.cc",
        "backend/files/file-watch-subscription.cc", "backend/system/environment-variable.cc", "backend/system/storage-volume-info.cc",
        "backend/impls/generic/posix-directories.cc")

    if not is_plat("windows", "mingw") then
        add_files("backend/impls/generic/posix-environment.cc")
        if not is_plat("android") then
            add_files("backend/impls/generic/posix-network-interfaces.cc")
        end
    end

    if xdg or haiku or is_plat("windows", "mingw", "macosx", "android", "harmony") then
        add_defines("NXR_PLATFORM_HAS_DESKTOP_SHORTCUT")
    end
    if xdg then
        add_files("backend/impls/generic/xdg-desktop-shortcut.cc")
    elseif haiku then
        add_files("backend/impls/haiku/desktop-shortcut.cc")
    end
    if is_plat("windows", "mingw", "linux", "macosx") then
        add_files("backend/files/file-snapshot.cc")
        add_defines("NXR_PLATFORM_HAS_FILE_WATCH", "NXR_PLATFORM_HAS_PROCESS_LIST", "NXR_PLATFORM_HAS_GLOBAL_INPUT")
    end
    if is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros") then
        add_files("backend/impls/generic/darwin-storage.cc", "backend/apple-network-interfaces.mm")
        add_frameworks("Network", {public = true})
        add_defines("NXR_PLATFORM_HAS_STORAGE_VOLUMES")
    elseif is_plat("linux", "android", "harmony") then
        add_files("backend/impls/generic/proc-storage.cc")
        add_defines("NXR_PLATFORM_HAS_STORAGE_VOLUMES")
    elseif is_plat("windows", "mingw") then
        add_defines("NXR_PLATFORM_HAS_STORAGE_VOLUMES")
    end
    if bsd or is_plat("windows", "mingw", "linux", "macosx", "iphoneos", "watchos", "applexros", "android", "harmony") then
        add_defines("NXR_PLATFORM_HAS_SINGLE_INSTANCE")
    end
    if bsd or is_plat("linux", "macosx", "iphoneos", "watchos", "applexros", "android", "harmony") then
        add_files("backend/impls/generic/posix-single-instance.cc")
    end
    if is_plat("linux", "macosx") then
        add_files("backend/impls/generic/posix-file-metadata.cc")
    end

    if is_plat("macosx", "iphoneos", "watchos", "applexros") then
        add_files("backend/apple-schedule.mm", "backend/apple-notification-queue.cc")
        add_frameworks("EventKit", "UserNotifications", {public = true})
    elseif not is_plat("android") then
        add_files("backend/impls/generic/schedule.cc")
    end

    if is_plat("windows", "mingw") then
        add_files("backend/impls/windows/*.cc|radio-observation.cc|status.cc")
        add_cxxflags("/utf-8", {tools = "cl"})
        on_config(function (target)
            local flags = {}
            if target:has_tool("cxx", "cl") then
                -- Older SDK projections require /await for <experimental/coroutine>.
                local probe = [[
                    #include <winrt/Windows.Devices.Radios.h>
                    #include <winrt/Windows.Foundation.Collections.h>
                    int main() { return 0; }
                ]]
                local function supports_radios(options)
                    return target:check_cxxsnippets(probe, {
                        configs = {languages = "cxx20", cxxflags = options, syslinks = {"windowsapp", "ole32"}}
                    })
                end
                if not supports_radios(flags) and supports_radios({"/await"}) then
                    flags = {"/await"}
                end
            end
            for _, file in ipairs({"radio-observation.cc", "status.cc"}) do
                target:add("files", path.join(target:scriptdir(), "backend/impls/windows", file),
                    {cxxflags = flags})
            end
        end)
        add_defines("NXR_PLATFORM_HAS_GLOBAL_SHORTCUT", "NXR_PLATFORM_HAS_SYSTEM_TRAY", "NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS")
        add_syslinks("advapi32", "dxva2", "iphlpapi", "ole32", "oleaut32", "powrprof", "psapi", "setupapi", "shell32", "user32", "uuid", "wbemuuid", "wlanapi", "ws2_32", {public = true})
        if is_plat("windows") then
            add_syslinks("windowsapp", {public = true})
        end
    elseif is_plat("macosx") then
        add_files("backend/impls/macos/*.mm", "backend/apple-cameras.mm")
        add_defines("NXR_PLATFORM_HAS_GLOBAL_SHORTCUT", "NXR_PLATFORM_HAS_SYSTEM_TRAY", "NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS")
        add_mxflags("-fobjc-arc")
        add_frameworks("AppKit", "Carbon", "CoreAudio", "AudioToolbox", "CoreBluetooth", "CoreGraphics", "CoreWLAN", "CoreServices", "Foundation", "IOKit", "ServiceManagement", "AVFoundation", "UniformTypeIdentifiers", {public = true})
    elseif is_plat("linux") then
        add_files("backend/impls/linux/*.cc")
        add_defines("NXR_PLATFORM_HAS_GLOBAL_SHORTCUT")
        add_syslinks("dl", "pthread", {public = true})
        add_rules("nxr.platform.linux-tray", "nxr.platform.linux-file-open")
    elseif is_plat("harmony") then
        includes("@builtin/check")
        -- API 12 already ships this header. Only newer SDKs declare the inventory and listener.
        check_cxxsnippets("NXR_PLATFORM_HAS_HARMONY_INPUT_DEVICES", [[
            #if __has_include(<multimodalinput/oh_input_manager.h>)
            #include <multimodalinput/oh_input_manager.h>
            #else
            #include <input/oh_input_manager.h>
            #endif
            using ListInputDevices = decltype(&OH_Input_GetDeviceIds);
            using ReadInputTags = decltype(&OH_Input_GetCapabilities);
            using RegisterInputListener = decltype(&OH_Input_RegisterDeviceListener);
        ]], {languages = "cxx20"})
        add_files("backend/impls/harmonyos/*.cc")
        add_defines("NXR_PLATFORM_HAS_ASYNC_DESKTOP_SHORTCUT_QUERY")
        add_syslinks("dl", "ace_napi.z", {public = true})
        add_headerfiles("(backend/impls/harmonyos/host/desktop-shortcut-binding.h)",
            "(backend/impls/harmonyos/host/bluetooth-binding.h)", {prefixdir = "platform"})
        add_installfiles("backend/impls/harmonyos/host/(desktop-shortcuts.ets)",
            "backend/impls/harmonyos/host/(bluetooth.ets)",
            {prefixdir = "share/nxr/platform/harmonyos-host"})
    elseif is_plat("android") then
        set_runtimes("c++_shared")
        add_defines("NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS")
        set_symbols("hidden")
        add_shflags("-Wl,-soname,libplatform.so", "-Wl,-z,max-page-size=16384", {force = true})
        add_files("backend/impls/android/backend.cc")
        add_installfiles("backend/impls/android/host/(build.gradle.kts)",
            "backend/impls/android/host/(consumer-rules.pro)",
            "backend/impls/android/host/(src/main/AndroidManifest.xml)",
            "backend/impls/android/host/(src/main/java/com/nxr/platform/*.java)",
            {prefixdir = "share/nxr/platform/android-host"})
    elseif is_plat("appletvos") then
        add_files("backend/impls/tvos/*.mm", "backend/apple-audio-observation.mm",
            "backend/apple-mobile-audio-devices.mm", "backend/apple-cameras.mm", "backend/apple-mobile-input-devices.mm")
        add_mxflags("-fobjc-arc")
        add_frameworks("AVFoundation", "CoreBluetooth", "Foundation", "GameController", {public = true})
    elseif is_plat("iphoneos", "watchos", "applexros") then
        add_files("backend/apple-audio-observation.mm", "backend/apple-mobile-audio-devices.mm")
        add_mxflags("-fobjc-arc")
        add_frameworks("AVFoundation", "CoreBluetooth", "Foundation", {public = true})
        if is_plat("watchos") then
            add_files("backend/impls/watchos/*.mm")
            add_frameworks("WatchKit", {public = true})
        else
            add_defines("NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS")
            add_files("backend/apple-document-open.mm")
            add_files("backend/apple-mobile-status.mm", "backend/apple-mobile-clipboard.mm", "backend/apple-cameras.mm", "backend/apple-mobile-input-devices.mm")
            if is_plat("applexros") then
                add_files("backend/impls/visionos/*.mm")
            else
                add_files("backend/impls/ios/*.mm")
            end
            -- Document presentation uses CoreGraphics to position the popover on iPad and visionOS.
            add_frameworks("UIKit", "CoreGraphics", "GameController", {public = true})
        end
    else
        add_files("backend/impls/generic/backend.cc", "backend/impls/generic/status.cc")
    end
target_end()

if os.projectdir() == os.scriptdir() then
    includes("../../benchmark/platform/xmake.lua")
end
