set_project("nerion")
set_version("0.1.0")
set_languages("cxx20")
set_xmakever("3.0.0")
add_rules("mode.debug", "mode.release")

includes("xmake.config.lua")
includes("common/build-options.lua")
includes("components/comet/options.lua")
if os.isfile(path.join(os.scriptdir(), "components/nerion/options.lua")) then
    includes("components/nerion/options.lua")
    includes("components/nerion-render/dawn-options.lua")
else
    includes("components/nerion-render/options.lua")
end
option("nerion_render_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build the node material renderer and its verification targets")
option_end()
includes("components/onnx/options.lua")
includes("components/picasso/options.lua")
includes("components/picasso/xpu/options.lua")
includes("components/rtc/options.lua")

option("tscc_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build the TypeScript compiler frontend and tests")
option_end()

if has_config("tscc_only") then
    includes("components/tscc/xmake.lua")
    includes("benchmark/tscc/xmake.lua")
    return
end

option("parallix_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only Parallix and its verification targets")
option_end()

option("parallix_vulkan")
    set_default(false)
    set_showmenu(true)
    set_description("Enable native Parallix execution with the Vulkan SDK")
option_end()

option("parallix_openvino")
    set_default("")
    set_showmenu(true)
    set_description("Optional OpenVINO runtime root with include and lib directories")
option_end()

option("parallix_apple_ml")
    set_default(false)
    set_showmenu(true)
    set_description("Enable Core ML, MPSGraph and Accelerate BNNS tensor execution")
option_end()

option("parallix_level_zero")
    set_default(false)
    set_showmenu(true)
    set_description("Enable Intel GPU execution with the Level Zero and ocloc SDKs")
option_end()

option("parallix_opencl")
    set_default(false)
    set_showmenu(true)
    set_description("Enable Parallix OpenCL execution with the platform SDK")
option_end()

option("parallix_hip")
    set_default("")
    set_showmenu(true)
    set_description("Optional AMD ROCm SDK root for HIP and HIPRTC execution")
option_end()

option("parallix_cuda")
    set_default("")
    set_showmenu(true)
    set_description("Optional CUDA Toolkit root for Parallix NVRTC compilation")
option_end()

option("glsl_compiler_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure the GLSL compiler, SPIR-V emitter and tests")
option_end()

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

option("bluetooth")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the Bluetooth LE client component")
option_end()

option("bluetooth_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Bluetooth LE client and its tests")
option_end()

option("bluetooth_bluez")
    set_default(true)
    set_showmenu(true)
    set_description("Enable the BlueZ backend on Linux")
option_end()

option("location_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the location component and its tests")
option_end()

option("crash_catcher_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only crash capture and its tests")
option_end()

option("crash_catcher")
    set_default(false)
    set_showmenu(true)
    set_description("Enable crash capture in the full build")
option_end()

option("crash_catcher_portable")
    set_default(false)
    set_showmenu(true)
    set_description("Record C++ termination without a native handler")
option_end()

option("crashpad_sdk")
    set_default("")
    set_showmenu(true)
    set_description("Crashpad installation prefix for the target ABI")
option_end()

option("me_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only current process queries, settings and tests")
option_end()

option("file_selector_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only native file selection and its tests")
option_end()

option("font_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only font outlines, extrusion and tests")
option_end()

option("system_fonts_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only the system font catalog and tests")
option_end()

option("env_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only the process environment library and tests")
option_end()

option("request_animation_frame_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only native animation frames and display queries")
option_end()

option("clipper_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only polygon clipping and its benchmarks")
option_end()

option("clipboard_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the clipboard and drag-and-drop component")
option_end()

option("asm_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only executable memory and assembler tests")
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

option("turbo_shape_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build the standalone geometry kernel and its tests")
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

option("sme")
    set_default("auto")
    set_showmenu(true)
    set_description("Build standalone shared memory services")
option_end()

option("sme_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the shared memory library and its verification targets")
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

includes("components/interpreter-py/options.lua")

option("interpreter")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the JavaScript interpreter or its platform support query")
option_end()

option("interpreter_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the JavaScript interpreter and its tests")
option_end()

option("interpreter_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build only the interpreter platform support queries, without a JS engine or debugger")
option_end()

option("interpreter_engine")
    set_default("v8")
    set_values("v8", "quickjs")
    set_showmenu(true)
    set_description("Select the JavaScript engine at build time")
option_end()

option("interpreter_quickjs_root")
    set_default("")
    set_showmenu(true)
    set_description("Use a QuickJS-NG 0.15 SDK containing include/quickjs.h and lib/")
option_end()

option("interpreter_quickjs_generational")
    set_default(false)
    set_showmenu(true)
    set_description("Enable experimental generational cycle collection in bundled QuickJS")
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
    set_description("Build the separate desktop DevTools server for V8 or bundled QuickJS")
option_end()

option("interpreter_inspector_headers")
    set_default("")
    set_showmenu(true)
    set_description("Directory containing v8-inspector.h from the selected V8 SDK")
option_end()

option("val_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the packed value component and its verification targets")
option_end()

option("gl_context_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only GL state snapshots and their tests")
option_end()

option("ini_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the INI component and its tests")
option_end()

option("setupman_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build the desktop installer generator and its package tests")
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

option("flexbox_layouter")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the standalone Flexbox layout library")
option_end()

option("flexbox_layouter_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Flexbox layout library")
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

option("ui_scripter")
    set_default(false)
    set_showmenu(true)
    set_description("Build JavaScript UI bindings using the interpreter component")
option_end()

option("ui_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the desktop UI and its demo and tests")
option_end()

option("ui_views")
    set_default("")
    set_showmenu(true)
    set_description("Comma-separated UI view names with transitive dependencies (empty uses xmake.config.lua)")
option_end()

option("ui_dead_strip")
    set_default(false)
    set_showmenu(true)
    set_description("Discard unused release UI sections without changing compiler speed optimization")
option_end()

option("ui_d3d12_only")
    set_default(false)
    set_showmenu(true)
    set_description("Use only D3D12 and CPU for Win32 presentation, without ANGLE")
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

option("ui_skia_path")
    set_default("auto")
    set_values("auto", "legacy", "pathdata")
    set_showmenu(true)
    set_description("Match Skia's SkPath layout. Auto reads the selected Skia GN build flags.")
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

option("av_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build AV and Audio with the unsupported backend and no media SDK")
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
    set_description("Configure only Capture, its dependencies and capture tests")
option_end()

option("capture_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build the dependency-free Capture API returning UNSUPPORTED")
option_end()

option("capture_ffmpeg")
    set_default(true)
    set_showmenu(true)
    set_description("Enable Capture's FFmpeg devices and PNG/MP4 output where available")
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

option("workspace")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the directory-backed workspace component")
option_end()

option("workspace_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only Workspace, Common and the workspace tests")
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
    set_description("Configure only compression, its selected dependencies and tests")
option_end()

option("zlib_deps_root")
    set_default("")
    set_showmenu(true)
    set_description("Probe the target compression SDK under this prefix")
option_end()

option("zlib_workers")
    set_default("auto")
    set_showmenu(true)
    set_description("Enable asynchronous compression through Common (auto on desktop with Abseil)")
option_end()

option("zlib_stub")
    set_default(false)
    set_showmenu(true)
    set_description("Build compression without native codecs or a worker pool")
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

option("mmkv")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the MMKV application settings component")
option_end()

option("mmkv_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only MMKV and its tests")
option_end()

includes("components/mmkv/options.lua")

option("strata")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the Strata versioned filesystem")
option_end()

option("pocket_folder_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build the PocketFolder desktop application and its shared components")
option_end()

option("strata_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only Strata and its tests")
option_end()

option("cache_disk")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the SQLite disk cache")
option_end()

option("cache_disk_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build only the disk cache and its tests")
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

includes("components/crypto/options.lua")

option("crypto")
    set_default("auto")
    set_showmenu(true)
    set_description("Build the native cryptography component")
option_end()

option("hardware_code_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build hardware code and its tests with Crypto and Seal")
option_end()

option("seal_only")
    set_default(false)
    set_showmenu(true)
    set_description("Build Seal, its signing tool and tests with Crypto")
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

option("memora_only")
    set_default(false)
    set_showmenu(true)
    set_description("Configure only the Memora shared heap and its tests")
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

includes("common/platform.lua")
includes("components/store/options.lua")
local common_platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
includes("components/zlib/targets.lua")
-- Standalone codec builds can run without Common. Only auto-enable the worker pool
-- when Common can resolve its target dependency.
if has_config("zlib_only") and is_plat("macosx", "linux", "windows", "mingw") and
    not has_config("zlib_stub") and get_config("zlib_workers") == nil and
    (get_config("abseil_root") or "") == "" then
    option("zlib_has_abseil")
        set_showmenu(false)
        on_check(function (option)
            import("lib.detect.find_package")
            local package = find_package("cmake::absl", {
                require_version = "20260817",
                configs = {search_mode = "config", link_libraries = {"absl::strings"}}
            })
            option:enable(package ~= nil)
        end)
    option_end()
end
XOS_ZLIB_TARGET = xos_zlib_target(get_config("plat") or os.host(), common_platform, {
    stub = has_config("zlib_stub"),
    workers = get_config("zlib_workers"),
    root = get_config("zlib_deps_root") or "",
    common = XOS_COMPONENTS.common and get_config("common") ~= false and
        (not has_config("zlib_only") or get_config("zlib_workers") == true or
         (get_config("abseil_root") or "") ~= "" or has_config("zlib_has_abseil"))
})
-- ROF requires both native file operations and the zlib wrapper.
XOS_ROF_STUB = common_platform.portable or not XOS_COMPONENTS.zlib or get_config("zlib") == false or
    has_config("zlib_stub")

-- Select the network backend before adding Common, Link Probe or any external packages.
includes("components/net/targets.lua")
NET_TARGET = xos_net_target(get_config("plat") or os.host(), common_platform, {
    native = has_config("net_native_downloads"),
    curl = (get_config("libcurl_root") or "") ~= "",
})

-- Resolve the AV profile before including Common, Net or managed media packages.
includes("components/av/targets.lua")
XOS_AV_TARGET = xos_av_target(get_config("plat") or os.host(), NET_TARGET, {
    stub = has_config("av_stub") or get_config("net") == false or not XOS_COMPONENTS.net,
    ffmpeg = (get_config("audio_ffmpeg_root") or "") ~= "",
})

includes("components/capture/targets.lua")
XOS_CAPTURE_TARGET = xos_capture_target(get_config("plat") or os.host(), common_platform, {
    stub = has_config("capture_stub"),
    use_ffmpeg = get_config("capture_ffmpeg") ~= false,
    common = XOS_COMPONENTS.common and get_config("common") ~= false,
    ffmpeg = (get_config("capture_ffmpeg_root") or "") ~= "" or (get_config("audio_ffmpeg_root") or "") ~= ""
})

local component_paths = {
    ["flexbox-layouter"] = "components/css-flexbox",
    ["glsl-compiler"] = "components/glsl",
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
    local flexbox_disabled = name == "flexbox-layouter" and get_config("flexbox_layouter") == false
    if flexbox_disabled or (name ~= "timer" and not XOS_COMPONENTS[name]) then
        target("xos_disabled_" .. name)
            set_kind("phony")
            on_load(function ()
                if flexbox_disabled then
                    raise("Component %s is disabled by --flexbox_layouter=n.", name)
                end
                raise("Component %s is disabled in xmake.config.lua.", name)
            end)
        target_end()
        return false
    end
    return true
end

XOS_BUILD_UI_CLIPBOARD = XOS_COMPONENTS["clipboard"] and get_config("clipboard") ~= false
XOS_BUILD_UI_ROF = XOS_COMPONENTS.rof and not XOS_ROF_STUB
-- Each configuration pass starts without a renderer dependency until its profile selects one.
XOS_BUILD_UI_NERION = false
local nerion_support_only = get_config("nerion_support_only") == true or
    get_config("nerion_support_only") == "y"

local function include_component(name, with_benchmarks)
    if not validate_component(name) then
        return false
    end
    includes((component_paths[name] or ("components/" .. name)) .. "/xmake.lua")
    if name == "ui" and with_benchmarks ~= false and is_plat("macosx", "windows", "linux") then
        includes("app/sr3d/xmake.lua")
    end
    if name == "mimalloc" and is_plat("windows") and XOS_MIMALLOC_PLATFORM.shared then
        add_rules("xos.common.mimalloc.windows-runtime")
    end
    local benchmark = "benchmark/" .. (benchmark_paths[name] or name) .. "/xmake.lua"
    if with_benchmarks ~= false and os.isfile(path.join(os.projectdir(), benchmark)) then
        if name ~= "picasso" or not has_config("picasso_xpu_only") then
            includes(benchmark)
        end
        if name == "picasso" and XOS_PICASSO_XPU.enabled then
            includes("benchmark/picasso/xpu/xmake.lua")
        end
    end
    return true
end

-- Desktop-only profiles skip the main component loop, so supply the same asset dependencies.
local function include_ui_assets()
    return not XOS_BUILD_UI_ROF or (include_component("zlib", false) and include_component("rof", false))
end

includes("components/interpreter/targets.lua")
local function require_ui_interpreter()
    local has_val = XOS_COMPONENTS.val and get_config("val") ~= false
    if not is_plat("macosx", "windows", "linux") or not XOS_COMPONENTS.interpreter or
       get_config("interpreter") == false or
       not xos_interpreter_target(common_platform.system, has_val).native then
        raise("--ui_scripter=y requires a desktop native interpreter and val. Try --interpreter_engine=quickjs")
    end
end

local function include_interpreter(standalone, ui_only)
    local has_val = XOS_COMPONENTS.val and get_config("val") ~= false
    XOS_INTERPRETER_TARGET = xos_interpreter_target(common_platform.system, has_val)
    if standalone and XOS_INTERPRETER_TARGET.native and not include_component("val", false) then
        return
    end
    if not include_component("interpreter", false) then
        return
    end
    if XOS_COMPONENTS["interpreter-binding"] then
        include_component("interpreter-binding", not ui_only)
    end
    if not ui_only then
        includes("benchmark/interpreter/xmake.lua")
    end
end

-- Decide whether there is a matching SDK before declaring packages or choosing Clang.
includes("components/rtc/targets.lua")
local rtc_custom = (get_config("rtc_webrtc_root") or "") ~= "" or
    (get_config("rtc_webrtc_url") or "") ~= ""
XOS_RTC_TARGET = xos_rtc_target(get_config("plat") or os.host(), get_config("arch") or os.arch(),
    get_config("appledev"), rtc_custom, has_config("rtc_stub"))
XOS_RTC_TARGET.system = common_platform.system
if has_config("rtc_only") and is_plat("linux") and XOS_RTC_TARGET.asset and
    not rtc_custom and not get_config("toolchain") then
    set_toolchains("clang")
end

-- Keep PocketFolder's shared ABI isolated from standalone component builds.
if has_config("pocket_folder_only") then
    if not is_plat("macosx", "windows", "linux") then
        raise("PocketFolder requires a desktop target.")
    end
    XOS_POCKET_SHARED = true
    if not include_ui_assets() then
        return
    end
    if is_plat("windows") then
        add_rules("utils.symbols.export_all")
    elseif is_plat("macosx") then
        add_rpathdirs("@loader_path")
    else
        add_rpathdirs("$ORIGIN")
    end
    if get_config("mimalloc") ~= false and XOS_COMPONENTS.mimalloc then
        include_component("mimalloc", false)
    end
    if XOS_BUILD_UI_CLIPBOARD then
        include_component("clipboard", false)
    end
    -- The Apple player uses AVFoundation. Other desktops share the project's AV decoder.
    XOS_POCKET_AV = not is_plat("macosx") and not XOS_AV_TARGET.stub and
        XOS_COMPONENTS.av and XOS_COMPONENTS.audio and get_config("av") ~= false and
        get_config("audio") ~= false
    if XOS_POCKET_AV or has_config("ui_video") then
        if not XOS_AV_TARGET.stub then
            if XOS_COMPONENTS["link-probe"] then
                include_component("link-probe", false)
            end
            if not include_component("net", false) then
                return
            end
        end
        if not include_component("audio", false) or not include_component("av", false) then
            return
        end
    end
    for _, name in ipairs({"common", "flexbox-layouter", "ui", "strata", "dll", "xcom", "crypto", "seal", "store"}) do
        if not include_component(name, false) then
            return
        end
    end
    if is_plat("linux") then
        include_component("platform", false)
    end
    includes("app/pocket-folder/xmake.lua")
    includes("benchmark/ui/motion.lua")
    includes("benchmark/pocket-folder/xmake.lua")
    return
end

-- Single-component builds load just the requested target and its prerequisites.
local profiles = {
    {"nerion_render_only", "nerion-render", "common"},
    {"sme_only", "sme"},
    {"glsl_compiler_only", "glsl-compiler"},
    {"parallix_only", "parallix"},
    {"rtc_only", "rtc"},
    {"picasso_only", "picasso"},
    {"picasso_xpu_only", "picasso"},
    {"mimalloc_only", "mimalloc"}, {"torrent_only", "torrent"},
    {"sensors_only", "sensors"}, {"bluetooth_only", "bluetooth"},
    {"crash_catcher_only", "crash-catcher"},
    {"request_animation_frame_only", "request-animation-frame"},
    {"location_only", "location"}, {"clipboard_only", "clipboard"},
    {"clipper_only", "clipper"},
    {"asm_only", "asm"},
    {"hooker_only", "hooker"}, {"barcode_only", "barcode"},
    {"barcode_creator_only", "barcode-creator"}, {"printer_slicer_only", "printer-slicer"},
    {"turbo_shape_only", "turbo-shape"},
    {"onnx_only", "onnx"},
    {"service_only", "service"}, {"comet_only", "comet"}, {"usb_only", "usb"}, {"ipc_only", "ipc"},
    {"link_probe_only", "link-probe"}, {"net_icmp_tracer_only", "net-icmp-tracer"},
    {"net_proxy_only", "net-proxy"}, {"lanhello_only", "lanhello"},
    {"memberlist_only", "memberlist"}, {"interpreter_only", "interpreter"},
    {"interpreter_py_only", "interpreter-py"},
    {"gl_context_only", "gl-context"},
    {"val_only", "val"}, {"ini_only", "ini"}, {"toml_only", "toml"}, {"timer_only", "timer"},
    {"include_blob_only", "include-blob"},
    {"setupman_only", "setupman", "ini"},
    {"net_p2p_only", "net-p2p"}, {"dll_only", "dll"}, {"xcom_only", "xcom", "dll"},
    {"memora_only", "memora"},
    {"subscriber_only", "subscriber"},
    {"hardware_code_only", "hardware-code", "crypto", "seal"},
    {"seal_only", "seal", "crypto"},
    {"crypto_only", "crypto"}, {"io_only", "io"}, {"local_store_only", "store"},
    {"mmkv_only", "mmkv"},
    {"file_selector_only", "file-selector"},
    {"font_only", "font"},
    {"system_fonts_only", "system-fonts"},
    {"env_only", "env"},
    {"me_only", "me"},
    {"workspace_only", "workspace", "common"},
    {"strata_only", "strata"},
    {"cache_disk_only", "cache-disk"},
    {"store_db_only", "store-db"}, {"os_only", "os"},
    {"zlib_only", "zlib"}, {"rof_only", "rof", "common"},
    {"capture_only", "capture"}, {"ui_only", "ui", "flexbox-layouter", "common"},
    {"flexbox_layouter_only", "flexbox-layouter"},
    {"common_only", "common"}, {"net_only", "net", "common"}, {"audio_only", "audio", "common"},
    {"av_only", "av", "common"},
}

for _, profile in ipairs(profiles) do
    if has_config(profile[1]) then
        local name = profile[2]
        if not validate_component(name) then
            return
        end
        if name == "parallix" and XOS_COMPONENTS.asm and get_config("asm") ~= false then
            include_component("asm", false)
        end
        if name == "net" and NET_TARGET.query_only then
            set_policy("run.autobuild", true)
            include_component("net")
            return
        end
        if name == "ui" and not is_plat("macosx", "windows", "linux") then
            include_component("ui")
            return
        end
        if XOS_AV_TARGET.stub and (name == "audio" or name == "av") then
            if name == "av" and not include_component("audio") then
                return
            end
            include_component(name)
            return
        end
        for index = 3, #profile do
            if not include_component(profile[index], false) then
                return
            end
        end
        if name == "strata" and get_config("mimalloc") ~= false and XOS_COMPONENTS.mimalloc then
            include_component("mimalloc", false)
        end
        if name == "capture" and XOS_CAPTURE_TARGET.encoding and not include_component("common", false) then
            return
        end
        if name == "zlib" and XOS_ZLIB_TARGET.workers and not include_component("common", false) then
            return
        end
        if name == "rof" and not XOS_ROF_STUB and not include_component("zlib", false) then
            return
        end
        if name == "ui" and not include_ui_assets() then
            return
        end
        if name == "ui" and get_config("ui_nerion") == true then
            if get_config("nerion") == false or not XOS_COMPONENTS.nerion or nerion_support_only then
                raise("--ui_nerion=y requires the full nerion component")
            end
            XOS_BUILD_UI_NERION = true
            include_component("nerion", false)
        end
        if name == "ui" and has_config("ui_scripter") then
            require_ui_interpreter()
            include_interpreter(true, true)
        end
        if name == "ui" and has_config("ui_video") then
            if get_config("av") == false or get_config("audio") == false then
                raise("--ui_video=y requires av and audio")
            end
            if not XOS_AV_TARGET.stub then
                if XOS_COMPONENTS["link-probe"] then
                    include_component("link-probe", false)
                end
                if not include_component("net", false) then
                    return
                end
            end
            if not include_component("audio", false) or not include_component("av", false) then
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
            if XOS_COMPONENTS["link-probe"] and common_platform.system ~= "watchos" then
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
            XOS_BUILD_INTERPRETER_INSPECTOR =
                XOS_COMPONENTS["interpreter-inspector"] and get_config("interpreter_inspector") == true
            include_interpreter(true)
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
local flexbox_layouter_enabled = enabled("flexbox-layouter")
local ui_enabled = common_enabled and flexbox_layouter_enabled and
    enabled("ui", desktop and has_path("skia_root"))
if ui_enabled and has_config("ui_scripter") then
    require_ui_interpreter()
end
local zlib_enabled = enabled("zlib")
local net_enabled = common_enabled and enabled("net")
local audio_enabled = (XOS_AV_TARGET.stub or net_enabled) and enabled("audio")
local av_enabled = audio_enabled and enabled("av")
if desktop and has_config("ui_video") and ui_enabled and not av_enabled then
    raise("--ui_video=y requires av and audio")
end
-- The library and its benchmark share the effective values after dependency selection.
XOS_BUILD_CAPTURE = enabled("capture")
XOS_BUILD_INTERPRETER_INSPECTOR = enabled("interpreter-inspector")

XOS_BUILD_UI_NERION = enabled("nerion") and not nerion_support_only and get_config("ui_nerion") ~= false
if get_config("ui_nerion") == true and not XOS_BUILD_UI_NERION then
    raise("--ui_nerion=y requires the full nerion component")
end

local components = {
    {"parallix", enabled("parallix")},
    {"interpreter-py", enabled("interpreter-py", false)},
    {"rtc", enabled("rtc", false)},
    {"picasso", enabled("picasso")},
    {"mimalloc", enabled("mimalloc", common_platform.system ~= "generic")},
    {"common", common_enabled},
    {"comet", enabled("comet")},
    {"minios", enabled("minios")},
    {"torrent", enabled("torrent")},
    {"bluetooth", enabled("bluetooth")},
    {"memberlist", enabled("memberlist")},
    {"crypto", enabled("crypto")},
    {"hardware-code", enabled("hardware-code")},
    {"seal", enabled("seal") and enabled("crypto")},
    {"io", enabled("io")},
    {"zlib", zlib_enabled},
    {"capture", XOS_BUILD_CAPTURE},
    {"flexbox-layouter", flexbox_layouter_enabled},
    {"ui", ui_enabled},
    {"link-probe", enabled("link-probe")},
    {"net", net_enabled},
    {"audio", audio_enabled},
    {"av", av_enabled},
    {"lanhello", enabled("lanhello")},
    {"store", enabled("store")},
    {"mmkv", enabled("mmkv")},
    {"file-selector", enabled("file-selector")},
    {"font", enabled("font")},
    {"system-fonts", enabled("system-fonts")},
    {"env", enabled("env")},
    {"me", enabled("me")},
    {"workspace", common_enabled and enabled("workspace")},
    {"strata", enabled("strata")},
    {"cache-disk", enabled("cache-disk")},
    {"store-db", enabled("store-db")},
    {"rof", common_enabled and enabled("rof")},
    {"os", (common_enabled or wasi or get_config("os_backend") == "wasi") and enabled("os")},
    {"sensors", enabled("sensors")},
    {"platform", (common_enabled or wasi) and enabled("platform")},
    {"ipc", enabled("ipc"), common_enabled},
    {"sme", enabled("sme")},
    {"memora", enabled("memora")},
    {"subscriber", enabled("subscriber")},
    {"dll", enabled("dll")},
    {"xcom", enabled("dll") and enabled("xcom")},
    {"net-icmp-tracer", enabled("net-icmp-tracer") and
        (enabled("link-probe") or wasi or has_config("net_icmp_tracer_stub"))},
    {"net-p2p", enabled("net-p2p")},
    {"net-proxy", enabled("net-proxy")},
    {"val", enabled("val")},
    {"gl-context", enabled("gl-context")},
    {"ini", enabled("ini")},
    {"setupman", desktop and enabled("setupman") and enabled("ini")},
    {"include-blob", enabled("include-blob")},
    {"toml", enabled("toml")},
    {"service", enabled("service")},
    {"usb", enabled("usb")},
    {"barcode", enabled("barcode")},
    {"barcode-creator", enabled("barcode-creator")},
    {"printer-slicer", enabled("printer-slicer")},
    {"turbo-shape", enabled("turbo-shape")},
    {"onnx", enabled("onnx")},
    {"crash-catcher", enabled("crash-catcher")},
    {"request-animation-frame", enabled("request-animation-frame")},
    {"clipboard", enabled("clipboard")},
    {"clipper", enabled("clipper")},
    {"asm", enabled("asm")},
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
if enabled("interpreter") then
    include_interpreter(false)
end
if common_enabled and enabled("nerion-render") then
    include_component("nerion-render")
end
if not (common_enabled and enabled("nerion")) then
    return
end

includes("components/nerion/xmake.lua")
includes("benchmark/xmake.lua")
