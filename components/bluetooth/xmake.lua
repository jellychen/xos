if os.projectdir() == os.scriptdir() then
    set_project("bluetooth")
end

local target_os = (get_config("target_os") or ""):lower()
local wasi = is_plat("wasi") or target_os == "wasi" or
    table.contains(table.wrap(get_config("toolchain")), "wasi")
local no_threads = wasi or is_plat("wasm", "emscripten", "generic") or
    target_os == "emscripten" or target_os == "generic"
local use_apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros", "visionos")
local use_windows = (is_plat("windows") or target_os == "windows") and
    not is_plat("cygwin") and target_os ~= "cygwin"
local use_android = is_plat("android") or target_os == "android" or target_os == "wearos"
local use_harmony = is_plat("harmony", "harmonyos", "ohos", "openharmony") or
    target_os == "harmonyos" or target_os == "ohos" or target_os == "openharmony"
local use_bluez = (is_plat("linux") or target_os == "linux") and has_config("bluetooth_bluez")

target("bluetooth")
    set_kind("static")
    if use_windows then
        set_languages("cxx20")
    end
    add_includedirs("../..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "components/bluetooth"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("*.cc", "backend/session.cc", "backend/uuid.cc")
    if wasi then
        add_cxxflags("-fno-exceptions")
    end
    if use_android or use_harmony then
        add_cxxflags("-fPIC", {tools = {"gcc", "gxx", "clang", "clangxx"}})
    end
    if use_android then
        add_headerfiles("(backend/android/android-host.h)", {prefixdir = "components/bluetooth"})
        add_installfiles("(backend/android/host/**)", {prefixdir = "share/xos/bluetooth"})
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
    elseif use_harmony then
        add_headerfiles("(backend/harmonyos/harmony-host.h)", {prefixdir = "components/bluetooth"})
        add_installfiles("(backend/harmonyos/host/**)", {prefixdir = "share/xos/bluetooth"})
    end
    on_config(function (target)
        local function backend_file(name)
            return path.join(target:scriptdir(), "backend", name)
        end
        if no_threads or not target:check_cxxsnippets([[
            #include <future>
            #include <thread>
            int main() {
                std::promise<int> result;
                auto future = result.get_future();
                std::thread worker([&] { result.set_value(0); });
                worker.join();
                try { return future.get(); } catch (...) { return 1; }
            }
        ]]) then
            target:add("defines", "XOS_BLUETOOTH_NO_THREADS", {public = true})
            target:add("files", backend_file("unsupported.cc"))
            return
        end

        target:add("files", backend_file("host-reply.cc"), backend_file("notification-queue.cc"),
            backend_file("operation-queue.cc"))
        if is_plat("linux", "bsd") or target_os == "linux" then
            target:add("syslinks", "pthread", {public = true})
        end
        local function check_winrt(flags)
            return target:check_cxxsnippets([[
                #include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
                #include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
                #include <winrt/Windows.Devices.Radios.h>
                #include <winrt/Windows.Foundation.Collections.h>
                #include <winrt/Windows.Foundation.Metadata.h>
                #include <winrt/Windows.Storage.Streams.h>
                int main() {
                    using namespace winrt::Windows::Devices::Bluetooth;
                    BluetoothLEDevice peer{nullptr};
                    return peer ? 1 : 0;
                }
            ]], {configs = {languages = "cxx20", cxxflags = flags, syslinks = {"windowsapp", "ole32"}}})
        end
        if use_apple then
            target:add("files", backend_file("apple/apple-backend.mm"), {mxxflags = "-fobjc-arc"})
            target:add("frameworks", "CoreBluetooth", "Foundation", {public = true})
        elseif use_windows and target:has_tool("cxx", "cl", "clang_cl") then
            local flags = {}
            if not check_winrt(flags) then
                -- Older SDK projections require experimental coroutine support.
                flags = {"/await"}
                if not target:has_tool("cxx", "cl") or not check_winrt(flags) then
                    target:add("files", backend_file("unsupported.cc"))
                    return
                end
            end
            target:add("files", backend_file("windows/windows-backend.cc"), {cxxflags = flags})
            target:add("defines", "NOMINMAX")
            target:add("syslinks", "windowsapp", "ole32", {public = true})
        elseif use_android and target:has_cxxincludes("jni.h") then
            target:add("files", backend_file("android/android-backend.cc"))
        elseif use_harmony then
            local host = target:check_cxxsnippets([[
                #include <napi/native_api.h>
                int main() {
                    auto volatile dispatch = &napi_create_threadsafe_function;
                    auto volatile cleanup = &napi_add_env_cleanup_hook;
                    return !dispatch || !cleanup;
                }
            ]], {configs = {syslinks = {"ace_napi.z"}}})
            local status = target:check_cxxsnippets([[
                #include <ConnectivityKit/bluetooth/oh_bluetooth.h>
                int main() {
                    decltype(&OH_Bluetooth_GetBluetoothSwitchState) query = nullptr;
                    return query != nullptr;
                }
            ]])
            if not host and not status then
                target:add("files", backend_file("unsupported.cc"))
                return
            end
            target:add("files", backend_file("harmonyos/harmony-status.cc"))
            if status then
                target:add("defines", "XOS_BLUETOOTH_HAS_PARTIAL_BACKEND")
                target:add("syslinks", "dl", {public = true})
            end
            if not host then
                return
            end
            target:add("files", backend_file("harmonyos/harmony-host.cc"),
                backend_file("harmonyos/harmony-backend.cc"))
            target:add("defines", "XOS_BLUETOOTH_HAS_HARMONY_HOST")
            target:add("syslinks", "ace_napi.z", {public = true})
        elseif use_bluez then
            import("lib.detect.find_package")
            local gio = find_package("pkgconfig::gio-2.0", {plat = target:plat(), arch = target:arch()})
            if not gio then
                target:add("files", backend_file("unsupported.cc"))
                return
            end
            target:add("files", backend_file("linux/*.cc"))
            target:add("includedirs", gio.includedirs)
            target:add("linkdirs", gio.linkdirs, {public = true})
            target:add("links", gio.links, {public = true})
            target:add("syslinks", gio.syslinks, {public = true})
            target:add("defines", gio.defines)
            target:add("cxxflags", gio.cxxflags)
        else
            target:add("files", backend_file("unsupported.cc"))
            return
        end
        target:add("defines", "XOS_BLUETOOTH_HAS_NATIVE_BACKEND")
    end)
target_end()
