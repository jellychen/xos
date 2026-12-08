local target_os = get_config("target_os")
local use_apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "visionos")
local use_windows = is_plat("windows") or target_os == "windows"
local use_android = is_plat("android") or target_os == "android"
local use_harmony = is_plat("harmony", "harmonyos", "ohos") or
    target_os == "harmonyos" or target_os == "ohos"
local use_bluez = (is_plat("linux") or target_os == "linux") and has_config("io_bluetooth_bluez")

target("io-bluetooth")
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "components/io-bluetooth"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("*.cc", "backend/host-reply.cc", "backend/notification-queue.cc", "backend/operation-queue.cc",
        "backend/session.cc", "backend/uuid.cc")
    if use_android or use_harmony then
        add_cxxflags("-fPIC", {tools = {"gcc", "gxx", "clang", "clangxx"}})
    end
    if use_apple then
        add_files("backend/apple/apple-backend.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("CoreBluetooth", "Foundation", {public = true})
        add_defines("XOS_BLUETOOTH_HAS_NATIVE_BACKEND")
    elseif use_windows then
        on_load(function (target)
            if target:has_tool("cxx", "cl", "clang_cl") then
                target:add("files", "backend/windows/windows-backend.cc")
                target:add("defines", "XOS_BLUETOOTH_HAS_NATIVE_BACKEND", "NOMINMAX")
                target:add("syslinks", "windowsapp", "ole32", {public = true})
            else
                target:add("files", "backend/unsupported.cc")
            end
        end)
    elseif use_android then
        add_files("backend/android/android-backend.cc")
        add_headerfiles("(backend/android/android-host.h)", {prefixdir = "components/io-bluetooth"})
        add_installfiles("(backend/android/host/**)", {prefixdir = "share/xos/io-bluetooth"})
        add_defines("XOS_BLUETOOTH_HAS_NATIVE_BACKEND")
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
    elseif use_harmony then
        add_files("backend/harmonyos/harmony-status.cc")
        add_defines("XOS_BLUETOOTH_TRY_HARMONY_STATUS")
        add_syslinks("dl", {public = true})
        add_headerfiles("(backend/harmonyos/harmony-host.h)", {prefixdir = "components/io-bluetooth"})
        add_installfiles("(backend/harmonyos/host/**)", {prefixdir = "share/xos/io-bluetooth"})
        on_config(function (target)
            if target:has_cxxincludes("napi/native_api.h") then
                target:add("files", "backend/harmonyos/harmony-host.cc",
                    "backend/harmonyos/harmony-backend.cc")
                target:add("defines", "XOS_BLUETOOTH_HAS_HARMONY_HOST", "XOS_BLUETOOTH_HAS_NATIVE_BACKEND")
                target:add("syslinks", "ace_napi.z", {public = true})
            end
        end)
    elseif use_bluez then
        add_files("backend/linux/*.cc")
        add_defines("XOS_BLUETOOTH_HAS_NATIVE_BACKEND")
        add_syslinks("pthread", {public = true})
        on_load(function (target)
            import("lib.detect.find_package")
            local gio = find_package("pkgconfig::gio-2.0")
            if not gio then
                raise("io-bluetooth requires gio-2.0 development files. Use --io_bluetooth_bluez=n to build without BlueZ.")
            end
            target:add("includedirs", gio.includedirs)
            target:add("linkdirs", gio.linkdirs, {public = true})
            target:add("links", gio.links, {public = true})
            target:add("syslinks", gio.syslinks, {public = true})
            target:add("defines", gio.defines)
            target:add("cxxflags", gio.cxxflags)
        end)
    else
        add_files("backend/unsupported.cc")
    end
target_end()
