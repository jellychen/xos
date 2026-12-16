if os.projectdir() == os.scriptdir() then
    set_project("capture")
end

local profile = XOS_CAPTURE_TARGET
local ffmpeg_root = get_config("capture_ffmpeg_root") or ""
if ffmpeg_root == "" then
    ffmpeg_root = get_config("audio_ffmpeg_root") or ""
end

if profile.encoding and ffmpeg_root == "" then
    add_requires("ffmpeg >=6.1", {system = false, configs = {shared = true, gpl = false, ffmpeg = false, zlib = true}})
end

rule("nxr.capture.wayland")
    on_load(function (target)
        local config = import("core.project.config")
        local find_package = import("lib.detect.find_package")
        local dependencies = {}
        for _, name in ipairs({"gio-unix-2.0", "gstreamer-app-1.0", "gstreamer-video-1.0"}) do
            local package = find_package("pkgconfig::" .. name, {system = true, external = true})
            if not package then
                assert(not config.get("capture_strict"), "Capture release requires " .. name .. " for Wayland")
                return
            end
            table.insert(dependencies, package)
        end
        target:add("defines", "NXR_CAPTURE_HAS_WAYLAND")
        for _, package in ipairs(dependencies) do
            target:add("sysincludedirs", package.sysincludedirs or {})
            target:add("linkdirs", package.linkdirs or {}, {public = true})
            target:add("links", package.links or {}, {public = true})
        end
    end)
rule_end()

rule("nxr.capture.x11")
    on_load(function (target)
        local config = import("core.project.config")
        local find_package = import("lib.detect.find_package")
        local xcb = find_package("pkgconfig::xcb", {system = true, external = true})
        assert(xcb or not config.get("capture_strict"), "Capture release requires xcb for X11")
        if xcb then
            target:add("files", path.join(os.scriptdir(), "platform/x11.cc"))
            target:add("defines", "NXR_CAPTURE_HAS_X11")
            target:add("sysincludedirs", xcb.sysincludedirs or {})
            target:add("linkdirs", xcb.linkdirs or {}, {public = true})
            target:add("links", xcb.links or {}, {public = true})
        end
    end)
rule_end()

target("capture")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/capture"})
    add_headerfiles("../../common/types/(system-support.h)", "../../common/types/(result.h)", {prefixdir = "common/types"})
    set_kind(is_plat("android") and not profile.stub and "shared" or "static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(capture.h)", {prefixdir = "components/capture"})
    add_installfiles("README.md", {prefixdir = "share/nxr/capture"})
    if profile.stub then
        add_files("platform/unsupported.cc")
        if profile.system == "wasi" or profile.system == "emscripten" then
            xos_common_portable_runtime(profile.system)
        end
    else
        add_files("capture.cc")
        add_defines(profile.desktop and "XOS_CAPTURE_DESKTOP" or "XOS_CAPTURE_NATIVE")
        if profile.system ~= "watchos" then
            add_files("pixels.cc")
        end
    end
    if profile.encoding and profile.system == "macos" then
        add_defines("XOS_CAPTURE_MACOS")
    end
    if profile.encoding then
        add_defines("XOS_CAPTURE_FFMPEG")
        add_deps("common")
        add_files("file-encoder.cc")
        if ffmpeg_root ~= "" then
            add_sysincludedirs(path.join(ffmpeg_root, "include"))
            add_linkdirs(path.join(ffmpeg_root, "lib"), {public = true})
            if profile.desktop then
                add_links("avdevice", {public = true})
            end
            add_links("avformat", "avcodec", "swscale", "swresample", "avutil", {public = true})
            -- External static FFmpeg archives do not carry their PNG encoder's zlib dependency.
            if profile.system ~= "windows" and os.isfile(path.join(ffmpeg_root, "lib", "libavcodec.a")) then
                add_syslinks("z", {public = true})
            end
            if is_plat("macosx", "linux", "bsd") then
                add_rpathdirs(path.join(ffmpeg_root, "lib"), {public = true})
            end
        else
            add_packages("ffmpeg", {public = true})
        end
    else
        add_files("unsupported-encoding.cc")
    end
    if profile.desktop then
        add_files("platform/desktop.cc")
        if profile.encoding then
            add_files("platform/ffmpeg-device.cc")
        end
        if profile.system == "windows" then
            add_files("platform/windows-screen.cc")
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
            add_syslinks("gdi32", "user32", {public = true})
            if profile.encoding then
                add_files("platform/windows-input.cc")
                add_syslinks("ole32", "strmiids", {public = true})
            end
        else
            add_files("platform/wayland.cc")
            if is_plat("linux", "bsd") then
                add_rules("nxr.capture.x11", "nxr.capture.wayland")
            end
        end
    elseif profile.apple then
        add_files("platform/apple.mm")
        add_mxflags("-fobjc-arc")
        add_frameworks("Foundation", "AVFoundation", "AVFAudio", "CoreMedia", "CoreVideo", {public = true})
        if is_plat("macosx") then
            add_frameworks("CoreGraphics", {public = true})
            add_ldflags("-Wl,-weak_framework,ScreenCaptureKit", {public = true, force = true})
        elseif is_plat("iphoneos", "appletvos", "applexros") then
            add_frameworks("ReplayKit", {public = true})
        end
    elseif not profile.stub and is_plat("android") then
        set_runtimes("c++_shared")
        add_shflags("-Wl,-z,max-page-size=16384", "-Wl,-z,common-page-size=16384", "-Wl,--no-undefined", {force = true})
        add_files("platform/android.cc")
        add_installfiles("platform/android/(org/nxr/capture/*.java)", {prefixdir = "share/nxr/capture/android/java"})
        add_installfiles("platform/android/(AndroidManifest.xml)", "platform/android/(consumer-rules.pro)",
            {prefixdir = "share/nxr/capture/android"})
    elseif not profile.stub and is_plat("harmony") then
        add_files("platform/harmony.cc")
        add_syslinks("native_avscreen_capture", "native_media_core", "native_buffer", "native_display_manager",
            "ohaudio", "ohcamera", "image_receiver", "ohimage", "native_image", {public = true})
    end
target_end()
