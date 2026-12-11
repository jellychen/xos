set_project("nerion")
set_version("0.1.0")
set_languages("cxx20")
set_xmakever("3.0.0")
add_rules("mode.debug", "mode.release")

includes("xmake.config.lua")
includes("common/build-options.lua")
includes("components/comet/options.lua")
includes("components/nerion/options.lua")
includes("components/onnx/options.lua")
includes("components/picasso/options.lua")

option("picasso")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the portable Picasso CPU rasterizer")
option_end()

option("picasso_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Picasso and its verification targets")
option_end()

option("mimalloc")
    set_default("auto")
    set_showmenu(true)
    set_description("Enable Common's mimalloc allocator for targets that depend on it")
option_end()

option("mimalloc_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the mimalloc component and its tests")
option_end()

option("mimalloc_override")
    set_default("auto")
    set_showmenu(true)
    set_values("auto", "required", "off")
    set_description("Select automatic, required or disabled mimalloc symbol replacement")
option_end()

option("torrent")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the BitTorrent component")
option_end()

option("torrent_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only BitTorrent and its loopback tests")
option_end()

option("service")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the HTTP, WebSocket and DNS server library")
option_end()

option("service_tls")
    set_default(true)
    set_showmenu(true)
    set_description("Enable HTTPS and WSS in the service library")
option_end()

option("service_protocols")
    set_default("")
    set_showmenu(true)
    set_description("Build only the comma-separated service protocols")
option_end()

for _, protocol in ipairs({"http", "websocket", "dns", "smtp", "ntp", "mqtt", "imap", "pop3", "ssh", "sftp"}) do
    option("service_" .. protocol)
        set_default(true)
        set_showmenu(true)
        set_description("Compile the " .. protocol .. " server")
    option_end()
end

option("sensors_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the sensors module and its tests")
option_end()

option("io_bluetooth")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the Bluetooth LE client component")
option_end()

option("io_bluetooth_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Bluetooth LE client and its tests")
option_end()

option("io_bluetooth_bluez")
    set_default(true)
    set_showmenu(true)
    set_description("Enable the BlueZ backend on Linux")
option_end()

option("location_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the location component and its tests")
option_end()

option("clipboard_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the clipboard and drag-and-drop component")
option_end()

option("hooker_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the global input hook and its verification targets")
option_end()

option("barcode_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only QR code scanning and its verification targets")
option_end()

option("barcode_creator_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure QR code generation and its verification targets")
option_end()

option("printer_slicer_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the FFF slicing library and its tests")
option_end()

option("service_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the HTTP, WebSocket and DNS server library and its tests")
option_end()

includes("components/usb/options.lua")

option("usb")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the USB host-access component")
option_end()

option("usb_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the USB host-access component and its tests")
option_end()

option("ipc_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only local IPC and its verification targets")
option_end()

option("ipc_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build local IPC with the unsupported backend")
option_end()

option("ipc_demo_only")
    set_default(false)
    set_description("Build the IPC activation example with its minimal dependencies")
option_end()

option("link_probe_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the network diagnostics library and its tests")
option_end()

option("net_icmp_tracer_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the ICMP route tracer and its tests")
option_end()

option("net_icmp_tracer_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build the ICMP route tracer without a native probing backend")
option_end()

option("net_proxy_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only system proxy, virtual networking and their tests")
option_end()

option("lanhello_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only LAN device discovery and its tests")
option_end()

option("lanhello_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build LAN device discovery with the unsupported backend for verification")
option_end()

option("memberlist_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the memberlist component and its verification targets")
option_end()

option("interpreter")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the desktop V8 interpreter")
option_end()

option("interpreter_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the desktop V8 interpreter and its tests")
option_end()

option("interpreter_v8_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing V8 SDK containing include/ and lib/")
option_end()

option("interpreter_v8_libs")
    set_default("v8_monolith")
    set_showmenu(true)
    set_description("Comma-separated library names for a custom V8 SDK")
option_end()

option("interpreter_v8_defines")
    set_default("")
    set_showmenu(true)
    set_description("Comma-separated ABI defines matching a custom V8 SDK")
option_end()

option("interpreter_inspector")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the separate desktop V8 Inspector server")
option_end()

option("interpreter_inspector_headers")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing v8-inspector.h from the selected V8 SDK")
option_end()

option("interpreter_civetweb_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing CivetWeb SDK with WebSocket support")
option_end()

option("val_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the packed value component and its verification targets")
option_end()

option("ini_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the INI component and its tests")
option_end()

option("include_blob_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the embedded file rule and its tests")
option_end()

option("toml_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the TOML component and its tests")
option_end()

option("timer_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Common timer and its tests")
option_end()

option("ui")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native desktop Skia and Yoga UI module")
option_end()

option("ui_nerion")
    set_default("auto")
    set_showmenu(true)
    set_description("Embed NerionView in UI (auto when building both components)")
option_end()

option("ui_video")
    set_default(false)
    set_showmenu(true)
    set_description("Enable the native VideoView and link the AV component into UI")
option_end()

option("ui_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the desktop UI and its demo and tests")
option_end()

option("ui_onetbb")
    set_default(false)
    set_showmenu(true)
    set_description("Use oneTBB for large rich text preparation and layout")
option_end()

option("ui_skia_libs")
    set_default("svg,skottie,sksg,skresources,skparagraph,skshaper,skunicode_icu,skunicode_core")
    set_showmenu(true)
    set_description("Comma-separated Skia UI modules in link order, before skia_libs")
option_end()

option("ui_expat_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing Expat installation for the XML layout loader")
option_end()

option("ui_fmt_root")
    set_default("")
    set_showmenu(true)
    set_description("Deprecated compatibility option. UI uses the fmt bundled in Common.")
option_end()

option("ui_windows_d3d")
    set_default(false)
    set_showmenu(true)
    set_description("Enable the native Win32 D3D12 fallback with a Skia SDK built with Direct3D")
option_end()

option("ui_macos_metal")
    set_default(true)
    set_showmenu(true)
    set_description("Enable AppKit Metal rendering with a Skia SDK built with Ganesh Metal")
option_end()

option("ui_vulkan")
    set_default(false)
    set_showmenu(true)
    set_description("Enable native desktop Vulkan presentation with a Skia SDK built with Vulkan")
option_end()

option("ui_webview2_sdk")
    set_default("")
    set_showmenu(true)
    set_description("Root of the extracted Microsoft.Web.WebView2 SDK for Win32 browser support")
option_end()

option("net")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the libcurl HTTP and WebSocket client")
option_end()

option("net_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Net and its tests")
option_end()

option("net_native_downloads")
    set_default(false)
    set_showmenu(true)
    set_description("Use the Apple URLSession HTTP backend")
option_end()

option("audio")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native audio reader, writer and mixer")
option_end()

option("audio_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Audio, its dependencies and tests")
option_end()

option("av")
    set_default("auto")
    set_showmenu(true)
    set_description("Build video playback and audio/video composition")
option_end()

option("av_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only AV, its dependencies and tests")
option_end()

option("audio_ffmpeg_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing FFmpeg 6.1 or newer SDK for Audio and AV")
option_end()

option("audio_ffmpeg_links")
    set_default("")
    set_showmenu(true)
    set_description("Additional comma-separated libraries for the external Audio and AV FFmpeg SDK")
option_end()

option("capture")
    set_default("auto")
    set_showmenu(true)
    set_description("Build screen, window, camera and microphone capture")
option_end()

option("capture_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Capture, Common and capture tests")
option_end()

option("capture_ffmpeg_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing FFmpeg 6.1 or newer SDK for Capture")
option_end()

option("capture_strict")
    set_default(false)
    set_showmenu(true)
    set_description("Require X11 and Wayland build dependencies on Linux and BSD")
option_end()

option("net_production")
    set_default(false)
    set_showmenu(true)
    set_description("Require Net production versions and TLS support from libcurl")
option_end()

option("net_full")
    set_default(false)
    set_showmenu(true)
    set_description("Enable Net production settings and full release verification")
option_end()

option("os_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only OS, Common and OS tests")
option_end()

option("common_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Common and its tests")
option_end()

option("io")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native stream I/O component")
option_end()

option("io_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the native stream I/O component and its tests")
option_end()

option("zlib")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native zlib, gzip, Brotli and Zstandard component")
option_end()

option("zlib_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Common and the native compression component and its tests")
option_end()

option("zlib_deps_root")
    set_default("")
    set_showmenu(true)
    set_description("Use installed Brotli and Zstandard libraries under a common prefix")
option_end()

option("rof_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only ROF, its packer and tests")
option_end()

option("local_store")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the LevelDB local storage component")
option_end()

option("local_store_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the local storage component")
option_end()

option("store_db")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the SQLite storage component")
option_end()

option("store_db_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the SQLite storage component and its tests")
option_end()

option("libcurl_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing libcurl installation for the HTTP and WebSocket client")
option_end()

option("libcurl_links")
    set_default("")
    set_showmenu(true)
    set_description("Comma-separated libraries for the supplied libcurl SDK, in link order")
option_end()

option("libcurl_static")
    set_default(false)
    set_showmenu(true)
    set_description("Use static libcurl declarations with an existing libcurl SDK")
option_end()

option("cares_root")
    set_default("")
    set_showmenu(true)
    set_description("c-ares installation used by an external Android libcurl")
option_end()

option("net_capture")
    set_default("auto")
    set_showmenu(true)
    set_description("Override the capture setting in components/net/xmake.config.lua")
option_end()

option("net_ssh")
    set_default("auto")
    set_showmenu(true)
    set_description("Override the SSH setting in components/net/xmake.config.lua")
option_end()

option("libssh2_root")
    set_default("")
    set_showmenu(true)
    set_description("Existing libssh2 installation for Net SSH")
option_end()

option("net_smb")
    set_default("auto")
    set_showmenu(true)
    set_description("Override the SMB setting in components/net/xmake.config.lua")
option_end()

option("libsmb2_root")
    set_default("")
    set_showmenu(true)
    set_description("Existing libsmb2 installation for Net SMB")
option_end()

option("crypto_openssl_root")
    set_default("")
    set_showmenu(true)
    set_description("Use a target OpenSSL 3.6+ SDK with include and lib directories")
option_end()

option("crypto")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native cryptography component")
option_end()

option("crypto_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the native cryptography component and its tests")
option_end()

option("net_p2p")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the C++20 peer-to-peer QUIC component")
option_end()

option("net_p2p_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the peer-to-peer QUIC component and its tests")
option_end()

option("net_p2p_quic")
    set_default(true)
    set_showmenu(true)
    set_description("Build the native QUIC backend when the target supports it")
option_end()

option("net_p2p_openssl_root")
    set_default("")
    set_showmenu(true)
    set_description("Use a target OpenSSL 3.6+ SDK with QUIC and raw public keys enabled")
option_end()

option("subscriber_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the event bus component and its tests")
option_end()

option("dll_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the dynamic library loader and its tests")
option_end()

option("xcom_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the XCOM runtime and its tests")
option_end()

local component_paths = {
    common = "common",
    audio = "components/av/audio",
    mimalloc = "common/mimalloc",
    timer = "common/timer",
    ["store-db"] = "components/store/db",
}
local benchmark_paths = {["store-db"] = "store/db"}
local option_names = {store = "local_store", ["store-db"] = "store_db"}
local wasi = is_plat("wasi") or (is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))

local function validate_component(name)
    if name ~= "timer" and not XOS_COMPONENTS[name] then
        target("xos_disabled_" .. name)
            set_kind("phony")
            on_load(function ()
                raise("Component %s is disabled in xmake.config.lua.", name)
            end)
        target_end()
        return false
    end
    return true
end

XOS_BUILD_UI_CLIPBOARD = XOS_COMPONENTS["clipboard"] and get_config("clipboard") ~= false
-- Each configuration pass starts without a renderer dependency until its profile selects one.
XOS_BUILD_UI_NERION = false

local function include_component(name, with_benchmarks)
    if not validate_component(name) then
        return false
    end
    includes((component_paths[name] or ("components/" .. name)) .. "/xmake.lua")
    if name == "mimalloc" and is_plat("windows") and get_config("mimalloc_override") ~= "off" then
        add_rules("xos.common.mimalloc.windows-runtime")
    end
    local benchmark = "benchmark/" .. (benchmark_paths[name] or name) .. "/xmake.lua"
    if with_benchmarks ~= false and os.isfile(path.join(os.projectdir(), benchmark)) then
        includes(benchmark)
    end
    return true
end

local function include_interpreter()
    if XOS_COMPONENTS["interpreter-binding"] then
        include_component("interpreter-binding")
    end
    include_component("interpreter")
end

-- Single-component builds load just the requested target and its prerequisites.
local profiles = {
    {"picasso_only", "picasso"},
    {"mimalloc_only", "mimalloc"}, {"torrent_only", "torrent"},
    {"sensors_only", "sensors"}, {"io_bluetooth_only", "io-bluetooth"},
    {"location_only", "location"}, {"clipboard_only", "clipboard"},
    {"hooker_only", "hooker"}, {"barcode_only", "barcode"},
    {"barcode_creator_only", "barcode-creator"}, {"printer_slicer_only", "printer-slicer"},
    {"onnx_only", "onnx"},
    {"service_only", "service"}, {"comet_only", "comet"}, {"usb_only", "usb"}, {"ipc_only", "ipc"},
    {"link_probe_only", "link-probe"}, {"net_icmp_tracer_only", "net-icmp-tracer"},
    {"net_proxy_only", "net-proxy"}, {"lanhello_only", "lanhello"},
    {"memberlist_only", "memberlist"}, {"interpreter_only", "interpreter"},
    {"val_only", "val"}, {"ini_only", "ini"}, {"toml_only", "toml"}, {"timer_only", "timer"},
    {"include_blob_only", "include-blob"},
    {"net_p2p_only", "net-p2p"}, {"dll_only", "dll"}, {"xcom_only", "xcom", "dll"},
    {"subscriber_only", "subscriber"},
    {"crypto_only", "crypto"}, {"io_only", "io"}, {"local_store_only", "store"},
    {"store_db_only", "store-db"}, {"os_only", "os"},
    {"zlib_only", "zlib", "common"}, {"rof_only", "rof", "common", "zlib"},
    {"capture_only", "capture", "common"}, {"ui_only", "ui", "common"},
    {"common_only", "common"}, {"net_only", "net", "common"}, {"audio_only", "audio", "common"},
    {"av_only", "av", "common"},
}

for _, profile in ipairs(profiles) do
    if has_config(profile[1]) then
        local name = profile[2]
        if not validate_component(name) then
            return
        end
        for index = 3, #profile do
            if not include_component(profile[index], false) then
                return
            end
        end
        if name == "ui" and get_config("ui_nerion") == true then
            if get_config("nerion") == false or not XOS_COMPONENTS.nerion then
                raise("--ui_nerion=y requires the nerion component")
            end
            XOS_BUILD_UI_NERION = true
            include_component("nerion", false)
        end
        if name == "ui" and has_config("ui_video") then
            if get_config("av") == false or get_config("audio") == false or
               get_config("net") == false then
                raise("--ui_video=y requires av, audio and net")
            end
            if XOS_COMPONENTS["link-probe"] then
                include_component("link-probe", false)
            end
            if not include_component("net", false) or
               not include_component("audio", false) or not include_component("av", false) then
                return
            end
        end
        if name == "ui" and XOS_BUILD_UI_CLIPBOARD then
            include_component("clipboard", false)
        end
        if name == "barcode-creator" and XOS_COMPONENTS.barcode and get_config("barcode") ~= false then
            include_component("barcode", false)
        end
        if name == "ipc" then
            set_policy("run.autobuild", true)
            if not has_config("ipc_demo_only") and not include_component("common", false) then
                return
            end
        elseif name == "net-icmp-tracer" and not wasi and not has_config("net_icmp_tracer_stub") then
            if not include_component("link-probe", false) then
                return
            end
        elseif name == "net" or name == "audio" or name == "av" then
            if name == "net" then
                set_policy("run.autobuild", true)
            end
            if XOS_COMPONENTS["link-probe"] then
                include_component("link-probe", name == "net")
            end
            if name ~= "net" and not include_component("net", name == "audio") then
                return
            end
            if name == "av" and not include_component("audio") then
                return
            end
        end
        if name == "interpreter" then
            if not include_component("val", false) then
                return
            end
            XOS_BUILD_INTERPRETER_INSPECTOR =
                XOS_COMPONENTS["interpreter-inspector"] and get_config("interpreter_inspector") == true
            include_interpreter()
        else
            include_component(name)
        end
        if name == "common" then
            includes("benchmark/timer/xmake.lua")
        end
        return
    end
end

local function enabled(name, available)
    local override = get_config(option_names[name] or name:gsub("-", "_"))
    return XOS_COMPONENTS[name] and override ~= false and
        (override == true or available ~= false)
end

local function has_path(name)
    local value = get_config(name)
    return type(value) == "string" and value ~= ""
end

local desktop = is_plat("macosx", "linux", "windows")
local common_enabled = enabled("common")
local zlib_enabled = common_enabled and enabled("zlib")
local net_enabled = common_enabled and enabled("net")
local capture_sdk = has_path("capture_ffmpeg_root") or has_path("audio_ffmpeg_root")
local audio_sdk = has_path("audio_ffmpeg_root")
local audio_enabled = net_enabled and enabled("audio",
    audio_sdk or not is_plat("harmony", "appletvos", "applexros", "watchos"))
local av_enabled = audio_enabled and enabled("av")
if has_config("ui_video") and enabled("ui", desktop and has_path("skia_root")) and
   not av_enabled then
    raise("--ui_video=y requires av, audio and net")
end
local mac_node_root = is_arch("arm64") and "/opt/homebrew/opt/node" or "/usr/local/opt/node"
local has_v8 = not is_plat("macosx") or has_path("interpreter_v8_root") or
    (os.isfile(path.join(mac_node_root, "include/node/v8.h")) and
     os.isfile(path.join(mac_node_root, "include/node/config.gypi")) and
     #os.files(path.join(mac_node_root, "lib/libnode.*.dylib")) == 1)

-- The library and its benchmark share the effective values after dependency selection.
XOS_BUILD_CAPTURE = common_enabled and enabled("capture",
    capture_sdk or not is_plat("harmony", "appletvos", "applexros", "bsd"))
XOS_BUILD_INTERPRETER_INSPECTOR = enabled("interpreter-inspector")

XOS_BUILD_UI_NERION = enabled("nerion") and get_config("ui_nerion") ~= false
if get_config("ui_nerion") == true and not XOS_BUILD_UI_NERION then
    raise("--ui_nerion=y requires the nerion component")
end

local components = {
    {"picasso", enabled("picasso")},
    {"mimalloc", enabled("mimalloc", desktop or is_plat("bsd"))},
    {"common", common_enabled},
    {"comet", enabled("comet", not wasi)},
    {"minios", enabled("minios")},
    {"torrent", enabled("torrent")},
    {"io-bluetooth", enabled("io-bluetooth")},
    {"memberlist", enabled("memberlist")},
    {"crypto", enabled("crypto")},
    {"io", enabled("io")},
    {"zlib", zlib_enabled},
    {"capture", XOS_BUILD_CAPTURE},
    {"ui", common_enabled and enabled("ui", desktop and has_path("skia_root"))},
    {"link-probe", enabled("link-probe")},
    {"net", net_enabled},
    {"audio", audio_enabled},
    {"av", av_enabled},
    {"lanhello", (common_enabled or has_config("lanhello_stub")) and enabled("lanhello")},
    {"store", enabled("store")},
    {"store-db", enabled("store-db")},
    {"rof", zlib_enabled and enabled("rof")},
    {"os", (common_enabled or wasi or get_config("os_backend") == "wasi") and enabled("os")},
    {"sensors", enabled("sensors")},
    {"platform", (common_enabled or wasi) and enabled("platform")},
    {"ipc", enabled("ipc"), common_enabled},
    {"subscriber", enabled("subscriber")},
    {"dll", enabled("dll")},
    {"xcom", enabled("dll") and enabled("xcom")},
    {"net-icmp-tracer", enabled("net-icmp-tracer") and
        (enabled("link-probe") or wasi or has_config("net_icmp_tracer_stub"))},
    {"net-p2p", enabled("net-p2p")},
    {"net-proxy", enabled("net-proxy")},
    {"val", enabled("val")},
    {"ini", enabled("ini")},
    {"include-blob", enabled("include-blob")},
    {"toml", enabled("toml")},
    {"service", enabled("service")},
    {"usb", enabled("usb")},
    {"barcode", enabled("barcode")},
    {"barcode-creator", enabled("barcode-creator")},
    {"printer-slicer", enabled("printer-slicer")},
    {"onnx", enabled("onnx")},
    {"clipboard", enabled("clipboard")},
    {"hooker", enabled("hooker")},
    {"location", enabled("location")},
}
for _, component in ipairs(components) do
    if component[2] then
        include_component(component[1], component[3])
    end
end
if common_enabled then
    includes("benchmark/timer/xmake.lua")
end
local inspector_requested = XOS_BUILD_INTERPRETER_INSPECTOR and
    get_config("interpreter_inspector") == true
if enabled("val") and enabled("interpreter", (desktop and has_v8) or inspector_requested) then
    include_interpreter()
end
if not (common_enabled and enabled("nerion")) then
    return
end

includes("components/nerion/xmake.lua")
includes("benchmark/xmake.lua")
