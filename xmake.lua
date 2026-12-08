set_project("nerion")
set_version("0.1.0")
set_languages("cxx20")
set_xmakever("3.0.0")
add_rules("mode.debug", "mode.release")

includes("components/minios/xmake.lua")
includes("benchmark/minios/xmake.lua")

option("torrent")
    set_default(false)
    set_showmenu(true)
    set_description("Build the BitTorrent component")
option_end()

option("torrent_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only BitTorrent and its loopback tests")
option_end()

if has_config("torrent") or has_config("torrent_only") then
    includes("components/torrent/xmake.lua")
    includes("benchmark/torrent/xmake.lua")
end

if has_config("torrent_only") then
    return
end

option("service")
    set_default(false)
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

option("target_os")
    set_default("")
    set_showmenu(true)
    set_description("Name the target OS when configuring a generic cross toolchain")
option_end()

option("sensors_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the sensors module and its tests")
option_end()

if has_config("sensors_only") then
    includes("components/sensors/xmake.lua")
    includes("benchmark/sensors/xmake.lua")
    return
end

option("io_bluetooth")
    set_default(false)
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

if has_config("io_bluetooth") or has_config("io_bluetooth_only") then
    includes("components/io-bluetooth/xmake.lua")
    includes("benchmark/io-bluetooth/xmake.lua")
end

if has_config("io_bluetooth_only") then
    return
end

option("location_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the location component and its tests")
option_end()

if has_config("location_only") then
    includes("components/location/xmake.lua")
    includes("benchmark/location/xmake.lua")
    return
end

option("clipboard_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the clipboard and drag-and-drop component")
option_end()

if has_config("clipboard_only") then
    includes("components/clipboard/xmake.lua")
    includes("benchmark/clipboard/xmake.lua")
    return
end

option("hooker_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the global input hook and its verification targets")
option_end()

if has_config("hooker_only") then
    includes("components/hooker/xmake.lua")
    includes("benchmark/hooker/xmake.lua")
    return
end

option("barcode_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only QR code scanning and its verification targets")
option_end()

if has_config("barcode_only") then
    includes("components/barcode/xmake.lua")
    includes("benchmark/barcode/xmake.lua")
    return
end

option("service_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the HTTP, WebSocket and DNS server library and its tests")
option_end()

if has_config("service_only") then
    includes("components/service/xmake.lua")
    includes("benchmark/service/xmake.lua")
    return
end

includes("components/usb/options.lua")

option("usb")
    set_default(false)
    set_showmenu(true)
    set_description("Build the USB host-access component")
option_end()

option("usb_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the USB host-access component and its tests")
option_end()

if has_config("usb_only") then
    includes("components/usb/xmake.lua")
    includes("benchmark/usb/xmake.lua")
    return
end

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

if has_config("ipc_only") then
    set_policy("run.autobuild", true)
    if not has_config("ipc_demo_only") then
        includes("common/xmake.lua")
    end
    includes("components/ipc/xmake.lua")
    includes("benchmark/ipc/xmake.lua")
    return
end

option("link_probe_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the network diagnostics library and its tests")
option_end()

if has_config("link_probe_only") then
    includes("components/link-probe/xmake.lua")
    includes("benchmark/link-probe/xmake.lua")
    return
end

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

if has_config("net_icmp_tracer_only") then
    includes("components/link-probe/xmake.lua")
    includes("components/net-icmp-tracer/xmake.lua")
    includes("benchmark/net-icmp-tracer/xmake.lua")
    return
end

option("net_proxy_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only system proxy, virtual networking and their tests")
option_end()

if has_config("net_proxy_only") then
    includes("components/net-proxy/xmake.lua")
    includes("benchmark/net-proxy/xmake.lua")
    return
end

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

if has_config("lanhello_only") then
    includes("components/lanhello/xmake.lua")
    includes("benchmark/lanhello/xmake.lua")
    return
end

option("memberlist_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the memberlist component and its verification targets")
option_end()

includes("components/memberlist/xmake.lua")
includes("benchmark/memberlist/xmake.lua")

if has_config("memberlist_only") then
    return
end

option("interpreter")
    set_default(false)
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
    set_default(false)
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

if has_config("interpreter_only") then
    includes("components/val/xmake.lua")
    includes("components/interpreter/xmake.lua")
    includes("components/interpreter-binding/xmake.lua")
    includes("benchmark/interpreter/xmake.lua")
    return
end

option("val_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the packed value component and its verification targets")
option_end()

if has_config("val_only") then
    includes("components/val/xmake.lua")
    includes("benchmark/val/xmake.lua")
    return
end

option("ini_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the INI component and its tests")
option_end()

if has_config("ini_only") then
    includes("components/ini/xmake.lua")
    includes("benchmark/ini/xmake.lua")
    return
end

option("toml_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the TOML component and its tests")
option_end()

if has_config("toml_only") then
    includes("components/toml/xmake.lua")
    includes("benchmark/toml/xmake.lua")
    return
end

option("timer_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Common timer and its tests")
option_end()

if has_config("timer_only") then
    includes("common/timer/xmake.lua")
    includes("benchmark/timer/xmake.lua")
    return
end

option("tbb_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing oneTBB installation for modules with oneTBB enabled")
option_end()

option("nerion_parallel")
    set_default(true)
    set_showmenu(true)
    set_description("Use oneTBB for Nerion CPU work. Disable for a serial Nerion build.")
option_end()

option("common_onetbb")
    set_default(false)
    set_showmenu(true)
    set_description("Build Common parallel algorithms with the oneTBB package")
option_end()

option("glm_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing GLM installation")
option_end()

option("stb_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing stb installation containing include/stb/stb_image.h")
option_end()

option("angle_headers")
    set_default("")
    set_showmenu(true)
    set_description("Use the specified ANGLE include directory for the GLES backend")
option_end()

option("gles_link")
    set_default("auto")
    set_showmenu(true)
    set_values("auto", "dynamic", "system", "angle")
    set_description("Linked GLES provider. Auto uses Android system EGL/GLES and desktop runtime loading")
option_end()

option("angle_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Directory with the EGL/GLES libraries produced by an ANGLE build")
option_end()

option("angle_libs")
    set_default("EGL_static,GLESv2_static")
    set_showmenu(true)
    set_description("Comma-separated link names for ANGLE and any additional target dependencies")
option_end()

option("vulkan")
    set_default(false)
    set_showmenu(true)
    set_description("Build the Vulkan backend against the platform loader")
option_end()

option("vulkan_headers")
    set_default("")
    set_showmenu(true)
    set_description("Vulkan SDK include directory, when not supplied by the platform")
option_end()

option("vulkan_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Vulkan SDK library directory, when not supplied by the platform")
option_end()

option("skia_root")
    set_default("")
    set_showmenu(true)
    set_description("Enable SkiaView with an existing Skia Ganesh SDK containing include/core/SkCanvas.h")
option_end()

option("skia_libdir")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing the Skia GPU libraries. Defaults to skia_root/lib")
option_end()

option("skia_libs")
    set_default("skia")
    set_showmenu(true)
    set_description("Comma-separated Skia libraries, including transitive static archive dependencies")
option_end()

option("ui")
    set_default(false)
    set_showmenu(true)
    set_description("Build the native desktop Skia and Yoga UI module")
option_end()

option("ui_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the desktop UI and its demo and tests")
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

option("bullet")
    set_default(false)
    set_showmenu(true)
    set_description("Build the optional Bullet rigid-body module")
option_end()

option("bullet_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing single-precision Bullet installation")
option_end()

option("viewer")
    set_default(false)
    set_showmenu(true)
    set_description("Build the desktop GLFW sample")
option_end()

option("glfw_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing installation of GLFW for the sample")
option_end()

option("net")
    set_default(false)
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
    set_default(false)
    set_showmenu(true)
    set_description("Build the native audio reader, writer and mixer")
option_end()

option("audio_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Audio, its dependencies and tests")
option_end()

option("audio_ffmpeg_root")
    set_default("")
    set_showmenu(true)
    set_description("Use an existing FFmpeg 6.1 or newer SDK for Audio")
option_end()

option("audio_ffmpeg_links")
    set_default("")
    set_showmenu(true)
    set_description("Additional comma-separated libraries for the external Audio FFmpeg SDK")
option_end()

option("capture")
    set_default(false)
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
    set_default(false)
    set_showmenu(true)
    set_description("Build the native stream I/O component")
option_end()

option("io_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the native stream I/O component and its tests")
option_end()

option("zlib")
    set_default(false)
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
    set_default(false)
    set_showmenu(true)
    set_description("Build the LevelDB local storage component")
option_end()

option("local_store_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the local storage component")
option_end()

option("store_db")
    set_default(false)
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
    set_default(false)
    set_showmenu(true)
    set_description("Build the native cryptography component")
option_end()

option("crypto_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the native cryptography component and its tests")
option_end()

option("net_p2p")
    set_default(false)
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

if has_config("net_p2p") or has_config("net_p2p_only") then
    includes("components/net-p2p/xmake.lua")
    includes("benchmark/net-p2p/xmake.lua")
end

if has_config("net_p2p_only") then
    return
end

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

if has_config("dll_only") then
    includes("components/dll/xmake.lua")
    includes("benchmark/dll/xmake.lua")
    return
end

if has_config("subscriber_only") then
    includes("components/subscriber/xmake.lua")
    includes("benchmark/subscriber/xmake.lua")
    return
end

if has_config("crypto") or has_config("crypto_only") then
    includes("components/crypto/xmake.lua")
    includes("benchmark/crypto/xmake.lua")
end

if has_config("crypto_only") then
    return
end

if has_config("io") or has_config("io_only") then
    includes("components/io/xmake.lua")
    includes("benchmark/io/xmake.lua")
end

if has_config("io_only") then
    return
end

if has_config("local_store_only") then
    includes("components/store/xmake.lua")
    includes("benchmark/store/xmake.lua")
    return
end

if has_config("store_db_only") then
    includes("components/store/db/xmake.lua")
    includes("benchmark/store/db/xmake.lua")
    return
end

if has_config("os_only") then
    includes("components/os/xmake.lua")
    includes("benchmark/os/xmake.lua")
    return
end

includes("common/xmake.lua")

if has_config("zlib") or has_config("zlib_only") then
    includes("components/zlib/xmake.lua")
    includes("benchmark/zlib/xmake.lua")
elseif has_config("rof_only") then
    includes("components/zlib/xmake.lua")
end

if has_config("zlib_only") then
    return
end

if has_config("rof_only") then
    includes("components/rof/xmake.lua")
    includes("benchmark/rof/xmake.lua")
    return
end

includes("benchmark/common/xmake.lua")
includes("benchmark/timer/xmake.lua")

if has_config("capture") or has_config("capture_only") then
    includes("components/capture/xmake.lua")
    includes("benchmark/capture/xmake.lua")
end

if has_config("capture_only") then
    return
end

if has_config("ui") or has_config("ui_only") then
    includes("components/ui/xmake.lua")
    includes("benchmark/ui/xmake.lua")
end

if has_config("ui_only") then
    return
end

if has_config("common_only") then
    return
end

if has_config("net") or has_config("net_only") or has_config("net_full") or has_config("net_native_downloads") or
   has_config("audio") or has_config("audio_only") then
    if has_config("net_only") or has_config("audio_only") then
        includes("components/link-probe/xmake.lua")
    end
    includes("components/net/xmake.lua")
    includes("benchmark/net/xmake.lua")
end

if has_config("audio") or has_config("audio_only") then
    includes("components/audio/xmake.lua")
    includes("benchmark/audio/xmake.lua")
end

if has_config("net_only") or has_config("audio_only") then
    if has_config("net_only") then
        set_policy("run.autobuild", true)
        includes("benchmark/link-probe/xmake.lua")
    end
    return
end

includes("components/lanhello/xmake.lua")
includes("benchmark/lanhello/xmake.lua")

if has_config("local_store") then
    includes("components/store/xmake.lua")
    includes("benchmark/store/xmake.lua")
end

if has_config("store_db") then
    includes("components/store/db/xmake.lua")
    includes("benchmark/store/db/xmake.lua")
end

if not has_config("zlib") then
    includes("components/zlib/xmake.lua")
end

includes("components/rof/xmake.lua")
includes("benchmark/rof/xmake.lua")
includes("components/os/xmake.lua")
includes("benchmark/os/xmake.lua")
includes("components/sensors/xmake.lua")
includes("benchmark/sensors/xmake.lua")
includes("components/platform/xmake.lua")
includes("benchmark/platform/xmake.lua")
includes("components/ipc/xmake.lua")
includes("benchmark/ipc/xmake.lua")
includes("components/subscriber/xmake.lua")
includes("benchmark/subscriber/xmake.lua")

includes("components/dll/xmake.lua")
includes("benchmark/dll/xmake.lua")
includes("components/link-probe/xmake.lua")
includes("benchmark/link-probe/xmake.lua")
includes("components/net-icmp-tracer/xmake.lua")
includes("benchmark/net-icmp-tracer/xmake.lua")
includes("components/net-proxy/xmake.lua")
includes("benchmark/net-proxy/xmake.lua")
includes("components/val/xmake.lua")
includes("benchmark/val/xmake.lua")
includes("components/ini/xmake.lua")
includes("benchmark/ini/xmake.lua")
includes("components/toml/xmake.lua")
includes("benchmark/toml/xmake.lua")
if has_config("service") then
    includes("components/service/xmake.lua")
    includes("benchmark/service/xmake.lua")
end
if has_config("usb") then
    includes("components/usb/xmake.lua")
    includes("benchmark/usb/xmake.lua")
end
includes("components/barcode/xmake.lua")
includes("benchmark/barcode/xmake.lua")
includes("components/clipboard/xmake.lua")
includes("benchmark/clipboard/xmake.lua")
includes("components/hooker/xmake.lua")
includes("benchmark/hooker/xmake.lua")
includes("components/video/xmake.lua")
includes("components/location/xmake.lua")
includes("benchmark/location/xmake.lua")

if has_config("interpreter") or has_config("interpreter_inspector") then
    includes("components/interpreter/xmake.lua")
    includes("components/interpreter-binding/xmake.lua")
    includes("benchmark/interpreter/xmake.lua")
end

local tbb_root = get_config("tbb_root")
local nerion_parallel = has_config("nerion_parallel")
local glm_root = get_config("glm_root")
local stb_root = get_config("stb_root")
local skia_root = get_config("skia_root")
local has_skia = skia_root and skia_root ~= ""
local bullet_root = get_config("bullet_root")
local has_bullet = has_config("bullet") or (bullet_root and bullet_root ~= "")
local angle_headers = get_config("angle_headers")
local has_angle_headers = angle_headers and angle_headers ~= ""
local gles_link = get_config("gles_link") or "auto"
if gles_link == "auto" then
    gles_link = is_plat("android") and "system" or "dynamic"
end
if nerion_parallel and (not tbb_root or tbb_root == "") and not has_config("common_onetbb") then
    add_requires("tbb 2022.1.0")
end
if not glm_root or glm_root == "" then
    add_requires("glm 1.0.3", {configs = {header_only = true}})
end
if not stb_root or stb_root == "" then
    add_requires("stb 2026.03.18")
end
if has_bullet and (not bullet_root or bullet_root == "") then
    add_requires("bullet3 3.25", {configs = {shared = false, double_precision = false}})
end

target("nerion")
    add_files("components/nerion/system-support.cc")
    add_headerfiles("common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("c11", "cxx20")
    add_deps("common")
    if is_plat("android") then
        -- The host links this archive into a JNI or NativeActivity shared library.
        add_cxflags("-fPIC")
    end
    add_installfiles("components/nerion/postprocess/pass/smaa-license.txt", "components/nerion/postprocess/pass/three-license.txt",
        "components/nerion/adapter/rect-area-ltc-license.txt",
        "components/nerion/asset/draco/draco-license.txt", "components/nerion/asset/gltf/cgltf-license.txt",
        "components/nerion/asset/webp/webp-license.txt", "components/nerion/asset/webp/webp-patents.txt",
        "components/nerion/asset/webp/webp-authors.txt",
        "components/nerion/asset/avif/libavif-license.txt", "components/nerion/asset/avif/dav1d-license.txt",
        "components/nerion/asset/meshopt/meshoptimizer-license.txt",
        "components/nerion/asset/ktx2/basis-license.txt", "components/nerion/asset/ktx2/basis-notice.txt",
        "components/nerion/asset/ktx2/zstd-license.txt",
        {prefixdir = "share/nerion/licenses"})
    add_includedirs(".", "components", {public = true})
    add_headerfiles("components/(nerion/*.h)", "components/(nerion/core/*.h)", "components/(nerion/view/*.h)",
        "components/(nerion/adapter/backend/backend.h)", "components/(nerion/compositor/frame-status.h)",
        "components/(nerion/adapter/backend/gles/gles-binding.h)",
        "components/(nerion/platform/*.h)", "components/(nerion/platform/apple/*.h)",
        "components/(nerion/renderable/*.h)",
        "components/(nerion/scene/geometry.h)", "components/(nerion/scene/group.h)", "components/(nerion/scene/mesh.h)",
        "components/(nerion/scene/geometry-bounds.h)", "components/(nerion/scene/geometry-group.h)",
        "components/(nerion/scene/draw-range.h)",
        "components/(nerion/scene/primitive-topology.h)",
        "components/(nerion/scene/layers.h)", "components/(nerion/scene/lod.h)", "components/(nerion/scene/lod-level.h)",
        "components/(nerion/scene/morph-channel.h)", "components/(nerion/scene/morph-target.h)", "components/(nerion/scene/morph-weights.h)",
        "components/(nerion/scene/material/*.h)", "components/(nerion/scene/ibl/environment.h)",
        "components/(nerion/scene/ibl/environment-box.h)",
        "components/(nerion/scene/object-3d.h)",
        "components/(nerion/scene/light/*.h)", "components/(nerion/scene/camera/*.h)", "components/(nerion/scene/scene.h)", "components/(nerion/scene/scene-bounds.h)",
        "components/(nerion/scene/clipping-plane.h)",
        "components/(nerion/scene/texture-color-space.h)", "components/(nerion/scene/texture-coordinates.h)",
        "components/(nerion/scene/texture-sampling.h)",
        "components/(nerion/scene/texture.h)",
        "components/(nerion/scene/fog/*.h)",
        "components/(nerion/scene/cube-texture.h)",
        "components/(nerion/scene/cube-render-target.h)",
        "components/(nerion/scene/vertex.h)")
    add_files("components/nerion/isolated.cc", "components/nerion/platform/*.cc", "components/nerion/scene/*.cc",
        "components/nerion/view/*.cc", "components/nerion/compositor/*.cc", "components/nerion/adapter/*.cc",
        "components/nerion/asset/*/*.cc", "components/nerion/utils/*.cc", "components/nerion/animation/*.cc", "components/nerion/scene/ibl/*.cc",
        "components/nerion/scene/camera/*.cc", "components/nerion/scene/light/*.cc",
        "components/nerion/scene/material/*.cc", "components/nerion/renderable/*.cc")
    add_files("components/nerion/asset/ktx2/vendor/transcoder/basisu_transcoder.cc",
        "components/nerion/asset/ktx2/vendor/zstd/zstddeclib.c")
    -- Keep the bundled decoder symbols separate from any Draco library used by the host.
    add_files("components/nerion/asset/draco/vendor/draco/**.cc", "components/nerion/asset/draco/primitive.cc", {
        defines = "draco=XOS::Nerion::Detail::Draco",
        sysincludedirs = "components/nerion/asset/draco/vendor"
    })
    add_files("components/nerion/asset/webp/vendor/src/**.c")
    add_sysincludedirs("components/nerion/asset/gltf/vendor", "components/nerion/asset/webp/vendor")
    local avif_vendor = "components/nerion/asset/avif/vendor/"
    local avif_defines = {"AVIF_CODEC_DAV1D=1"}
    if is_plat("macosx", "iphoneos") then
        table.insert(avif_defines, "_DARWIN_C_SOURCE=1")
    elseif is_plat("linux", "android") then
        table.insert(avif_defines, "_POSIX_C_SOURCE=200809L")
        add_syslinks("m", {public = true})
    end
    -- Compile the portable decoder and the upstream image scaler into the same static archive.
    add_files(avif_vendor .. "libavif/src/*.c", avif_vendor .. "libavif/third_party/libyuv/source/*.c",
        avif_vendor .. "dav1d/src/*.c", avif_vendor .. "dav1d/bitdepth/*.c", {
            defines = avif_defines,
            sysincludedirs = {avif_vendor .. "libavif/include", avif_vendor .. "libavif/third_party/libyuv/include",
                avif_vendor .. "dav1d", avif_vendor .. "dav1d/include"}
        })
    -- The wrappers compile each template separately with 8-bit and 16-bit sample storage.
    remove_files(avif_vendor .. "dav1d/src/*_tmpl.c")
    add_headerfiles("components/(nerion/asset/model/*.h)",
        "components/(nerion/asset/gaussian/*.h)",
        "components/(nerion/asset/gltf/gltf-loader.h)", "components/(nerion/asset/gltf/gltf-asset.h)",
        "components/(nerion/asset/fbx/fbx-loader.h)", "components/(nerion/asset/obj/obj-loader.h)",
        "components/(nerion/animation/*.h)", "components/(nerion/postprocess/post-effect.h)",
        "components/(nerion/postprocess/post-capture.h)",
        "components/(nerion/postprocess/ssao-options.h)",
        "components/(nerion/postprocess/sao-options.h)",
        "components/(nerion/postprocess/gtao-options.h)",
        "components/(nerion/postprocess/ssr-options.h)",
        "components/(nerion/postprocess/fullscreen-shader.h)",
        "components/(nerion/postprocess/shader-options.h)",
        "components/(nerion/postprocess/shader-sources.h)",
        "components/(nerion/postprocess/glitch-options.h)",
        "components/(nerion/postprocess/output-transform.h)", "components/(nerion/postprocess/tone-mapping.h)",
        "components/(nerion/postprocess/color-lut.h)", "components/(nerion/postprocess/halftone-options.h)",
        "components/(nerion/postprocess/unreal-bloom-options.h)",
        "components/(nerion/postprocess/ssaa-options.h)",
        "components/(nerion/postprocess/render-pixelated-options.h)",
        "components/(nerion/postprocess/outline-options.h)",
        "components/(nerion/postprocess/taa-options.h)",
        "components/(nerion/postprocess/screen-space-reflection-options.h)",
        "components/(nerion/postprocess/screen-space-indirect-light-options.h)",
        "components/(nerion/postprocess/screen-space-ambient-occlusion-options.h)",
        "components/(nerion/scene/skin.h)", "components/(nerion/scene/skin-vertex.h)")
    add_files("components/nerion/postprocess/*.cc", "components/nerion/postprocess/pass/*.cc")
    add_files("components/nerion/physics/collider.cc", "components/nerion/physics/rigid-body-options.cc")
    add_headerfiles("components/(nerion/physics/collider.h)", "components/(nerion/physics/physics-body-properties.h)",
        "components/(nerion/physics/rigid-body-options.h)", "components/(nerion/physics/world-options.h)")
    if has_bullet then
        add_defines("NXR_HAS_BULLET", {public = true})
        add_files("components/nerion/physics/physics-world.cc", "components/nerion/physics/rigid-body.cc")
        add_headerfiles("components/(nerion/physics/physics-world.h)",
            "components/(nerion/physics/ray-hit.h)", "components/(nerion/physics/rigid-body.h)")
        if bullet_root and bullet_root ~= "" then
            add_sysincludedirs(path.join(bullet_root, "include", "bullet"))
            add_linkdirs(path.join(bullet_root, "lib"), {public = true})
            add_links("BulletDynamics", "BulletCollision", "LinearMath", {public = true})
        else
            add_packages("bullet3", {public = true})
        end
    end
    if has_skia then
        local skia_libdir = get_config("skia_libdir") or ""
        add_defines("NXR_HAS_SKIA", "SK_GANESH", {public = true})
        add_sysincludedirs(skia_root, {public = true})
        add_linkdirs(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"), {public = true})
        add_links(get_config("skia_libs"):split(","), {public = true})
        add_files("components/nerion/adapter/skia/*.cc")
    end
    if nerion_parallel then
        add_defines("NXR_NERION_PARALLEL")
        if tbb_root and tbb_root ~= "" then
            local tbb_libdir = path.join(tbb_root, "lib")
            local tbb_lib = "tbb"
            if is_plat("windows", "mingw") then
                -- Match external oneTBB distributions that ship versioned import libraries.
                if os.isfile(path.join(tbb_libdir, "tbb12.lib")) or
                    os.isfile(path.join(tbb_libdir, "libtbb12.dll.a")) then
                    tbb_lib = "tbb12"
                end
                add_defines("__TBB_NO_IMPLICIT_LINKAGE")
            else
                add_rpathdirs(tbb_libdir, {public = true})
            end
            add_includedirs(path.join(tbb_root, "include"))
            add_linkdirs(tbb_libdir, {public = true})
            add_links(tbb_lib, {public = true})
        else
            add_packages("tbb", {public = true})
        end
    end
    if glm_root and glm_root ~= "" then
        add_includedirs(path.join(glm_root, "include"))
    else
        add_packages("glm")
    end
    if stb_root and stb_root ~= "" then
        add_sysincludedirs(path.join(stb_root, "include"))
    else
        add_packages("stb")
    end
    if is_plat("macosx", "iphoneos") then
        add_files("components/nerion/adapter/backend/metal/device.mm",
            "components/nerion/adapter/backend/metal/mesh-instance-stream.mm",
            "components/nerion/platform/apple/surface.mm")
        add_defines("NXR_HAS_METAL")
        add_mxflags("-fobjc-arc", {force = true})
        add_frameworks("CoreFoundation", "Foundation", "Metal", "QuartzCore", {public = true})
        if has_skia then
            add_defines("SK_METAL")
            add_files("components/nerion/adapter/backend/metal/skia-context.mm")
            add_frameworks("CoreGraphics", "CoreText", "ImageIO", "IOSurface", {public = true})
            if is_plat("macosx") then
                add_frameworks("AppKit", "OpenGL", {public = true})
            end
        end
    end
    if has_angle_headers or is_plat("android") then
        if has_angle_headers then
            add_includedirs(angle_headers)
        end
        add_defines("NXR_HAS_GLES")
        add_files("components/nerion/adapter/backend/gles/*.cc")
        if has_skia then
            add_defines("SK_GL")
        else
            remove_files("components/nerion/adapter/backend/gles/skia-context.cc")
        end
        if gles_link == "system" then
            add_defines("NXR_GLES_LINKED")
            add_syslinks("EGL", is_plat("android") and "GLESv3" or "GLESv2", {public = true})
        elseif gles_link == "angle" then
            add_defines("NXR_GLES_LINKED", "NXR_GLES_LINKED_ANGLE", "KHRONOS_STATIC")
            local directory = get_config("angle_libdir")
            if directory and directory ~= "" then
                add_linkdirs(directory, {public = true})
                if is_plat("macosx", "linux") then
                    add_rpathdirs(directory, {public = true})
                end
            end
            add_links(get_config("angle_libs"):split(","), {public = true})
        end
        if is_plat("android", "linux") then
            add_syslinks("dl", {public = true})
        end
    end
    if has_config("vulkan") then
        local sdk = os.getenv("VULKAN_SDK") or ""
        local headers = get_config("vulkan_headers") or ""
        local library = get_config("vulkan_libdir") or ""
        if headers == "" and sdk ~= "" then
            headers = path.join(sdk, is_plat("windows") and "Include" or "include")
        end
        if library == "" and sdk ~= "" then
            library = path.join(sdk, is_plat("windows") and "Lib" or "lib")
        end
        if headers ~= "" then
            add_sysincludedirs(headers)
        end
        if library ~= "" then
            add_linkdirs(library, {public = true})
            if is_plat("macosx", "linux") then
                add_rpathdirs(library, {public = true})
            end
        end
        add_defines("NXR_HAS_VULKAN")
        add_files("components/nerion/adapter/backend/vulkan/*.cc")
        if has_skia then
            add_defines("SK_VULKAN")
        else
            remove_files("components/nerion/adapter/backend/vulkan/skia-context.cc")
        end
        if is_plat("macosx", "iphoneos") then
            add_defines("VK_USE_PLATFORM_METAL_EXT")
        elseif is_plat("windows") then
            add_defines("NOMINMAX")
        elseif is_plat("android") then
            add_defines("VK_USE_PLATFORM_ANDROID_KHR")
        end
        add_links(is_plat("windows") and "vulkan-1" or "vulkan", {public = true})
    end
target_end()

includes("benchmark/xmake.lua")
