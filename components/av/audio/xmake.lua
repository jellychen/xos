if os.projectdir() == os.scriptdir() then
    set_project("audio")
end

local ffmpeg_root = get_config("audio_ffmpeg_root") or ""
if not XOS_AV_TARGET.stub and ffmpeg_root == "" then
    local capture_enabled = XOS_BUILD_CAPTURE
    if capture_enabled == nil then
        capture_enabled = get_config("capture") == true
    end
    add_requires("ffmpeg >=6.1", {system = false, configs = {
        shared = true, gpl = false, ffmpeg = false, zlib = capture_enabled}})
end
if not XOS_AV_TARGET.stub and is_plat("android") then
    add_requires("oboe 1.10.0", {system = false, configs = {runtimes = "c++_shared"}})
end
if not XOS_AV_TARGET.stub and is_plat("bsd") then
    option("nxr_audio_openbsd_output")
        set_showmenu(false)
        add_cxxsnippets("openbsd", [[
            #ifndef __OpenBSD__
            #error Requires an OpenBSD target
            #endif
        ]])
    option_end()
end

target("audio")
    add_headerfiles("(system-support.h)", {prefixdir = "components/av/audio"})
    add_headerfiles("../../../common/types/(system-support.h)", "../../../common/types/(result.h)",
        {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("../../..", {public = true})
    add_headerfiles("../(async.h)", "../(error.h)", {prefixdir = "components/av"})
    add_headerfiles("(audio.h)", "(audio-buffer.h)", "(audio-bus-id.h)", "(audio-byte-io.h)",
        "(audio-context.h)", "(audio-convert-options.h)",
        "(audio-device-status.h)",
        "(audio-format.h)", "(audio-info.h)", "(audio-mixer.h)", "(audio-mixer-stats.h)", "(audio-play-options.h)",
        "(audio-packet.h)", "(audio-progress.h)", "(audio-reader.h)", "(audio-remux-options.h)",
        "(audio-sample.h)", "(audio-track-info.h)", "(audio-voice-id.h)", "(audio-write-options.h)",
        "(audio-writer.h)", {prefixdir = "components/av/audio"})

    if is_plat("windows", "mingw") then
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    elseif is_plat("android", "harmony") then
        add_cxflags("-fPIC")
    end
    if XOS_AV_TARGET.stub then
        add_defines("XOS_AV_STUB", {public = true})
        add_includedirs("../..", {public = true})
        add_headerfiles("../../net/(core/stop-token.h)", {prefixdir = "net"})
        add_headerfiles("../../../common/thread/(stop-*.h)", {prefixdir = "common/thread"})
        add_files("system-support.cc")
        if not XOS_AV_TARGET.sync_only then
            add_files("audio-buffer.cc", "audio-context.cc", "audio-mixer.cc", "audio-stream.cc",
                "unsupported/*.cc")
            if NET_TARGET.platform.pthread then
                add_syslinks("pthread", {public = true})
            elseif is_plat("android") then
                set_runtimes("c++_shared")
            end
        else
            add_defines("XOS_AV_SYNC_ONLY", {public = true})
            add_files("unsupported/audio-context.cc")
        end
        target_end()
        return
    end
    add_deps("net", "common")
    add_files("*.cc", "platform/audio-output.cc")

    if ffmpeg_root ~= "" then
        -- Keep /usr/include in the compiler's default order for libc include_next wrappers.
        if not (is_plat("linux", "bsd") and path.absolute(ffmpeg_root) == "/usr") then
            add_sysincludedirs(path.join(ffmpeg_root, "include"))
            add_linkdirs(path.join(ffmpeg_root, "lib"), {public = true})
            if is_plat("macosx", "linux", "bsd") then
                add_rpathdirs(path.join(ffmpeg_root, "lib"), {public = true})
            end
        end
        add_links("avformat", "avcodec", "swresample", "avutil", {public = true})
        local extra_links = get_config("audio_ffmpeg_links") or ""
        if extra_links ~= "" then
            add_links(extra_links:split(","), {public = true})
        end
        -- Static SDKs can pull zlib through bundled codecs even when playing only audio.
        if is_plat("macosx", "iphoneos", "appletvos", "applexros", "watchos", "android") and
           os.isfile(path.join(ffmpeg_root, "lib", "libavcodec.a")) then
            add_syslinks("z", {public = true})
        end
    else
        add_packages("ffmpeg", {public = true})
    end

    if is_plat("macosx", "iphoneos", "appletvos", "applexros") then
        add_files("platform/apple/*.cc")
        if is_plat("macosx") then
            add_files("platform/macos/*.cc")
        else
            add_files("platform/ios/*.cc")
        end
        add_frameworks("AudioToolbox", {public = true})
    elseif is_plat("watchos") then
        add_files("platform/watchos/*.mm")
        add_mxflags("-fobjc-arc")
        add_frameworks("AVFAudio", "Foundation", {public = true})
    elseif is_plat("windows", "mingw") then
        add_files("platform/windows/*.cc")
        add_syslinks("winmm", {public = true})
    elseif is_plat("linux") then
        add_files("platform/linux/*.cc")
        add_syslinks("asound", "pthread", {public = true})
    elseif is_plat("bsd") then
        add_files("platform/bsd/*.cc", "platform/generic/audio-output.cc")
        add_defines("NXR_AUDIO_BSD_BACKEND")
        add_options("nxr_audio_openbsd_output")
        if has_config("nxr_audio_openbsd_output") then
            add_syslinks("sndio", {public = true})
        end
    elseif is_plat("android") then
        add_files("platform/android/*.cc")
        set_runtimes("c++_shared")
        add_packages("oboe", {public = true})
        add_syslinks("OpenSLES", "log", "dl", {public = true})
    elseif is_plat("harmony") then
        add_files("platform/harmonyos/*.cc")
        add_syslinks("ohaudio", {public = true})
    else
        add_defines("XOS_AUDIO_GENERIC_BACKEND")
        add_files("platform/generic/*.cc")
    end
target_end()
