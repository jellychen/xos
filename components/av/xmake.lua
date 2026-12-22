if os.projectdir() == os.scriptdir() then
    set_project("av")
end

target("av")
    set_kind("static")
    set_languages("cxx20")
    add_deps("audio")
    add_files("system-support.cc")
    add_includedirs("../..", {public = true})
    add_headerfiles("(av.h)", "(error.h)", "(system-support.h)", {prefixdir = "components/av"})
    add_headerfiles("video/(system-support.h)", "video/(video-clip.h)", "video/(clip-fade.h)",
        "video/(video-decode-options.h)", "video/(video-frame.h)", "video/(video-surface.h)", "video/(video-info.h)",
        "video/(video-player.h)", "video/(video-reader.h)",
        "video/(composition*.h)", "video/(media-source.h)", "video/(export-job.h)", "video/(av-capabilities.h)", "video/(video-placement.h)", "video/(audio-clip.h)", "video/(mux-options.h)",
        {prefixdir = "components/av/video"})

    if is_plat("windows", "mingw") then
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    elseif is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("android", "harmony") then
        add_cxflags("-fPIC")
    end
    if XOS_AV_TARGET.stub then
        add_files("video/system-support.cc", "video/media-source.cc",
            "video/composition-clips.cc", "video/export-job.cc", "unsupported/*.cc")
        add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    else
        add_files("video/*.cc")
        if is_plat("windows", "mingw") then
            add_files("video/windows/shared-picture.cc", "video/windows/rgba-bridge.cc")
            add_defines("XOS_AV_D3D11_SHARE")
        end
        local ffmpeg_root = get_config("audio_ffmpeg_root") or ""
        if ffmpeg_root ~= "" then
            if not (is_plat("linux", "bsd") and path.absolute(ffmpeg_root) == "/usr") then
                add_sysincludedirs(path.join(ffmpeg_root, "include"))
            end
            add_links("swscale", {public = true})
        end
        if is_plat("android") then
            add_defines("XOS_AV_MEDIACODEC")
            add_syslinks("mediandk", {public = true})
        elseif is_plat("macosx", "iphoneos", "appletvos", "applexros") then
            add_frameworks("CoreFoundation", "CoreMedia", "CoreVideo", "VideoToolbox", {public = true})
        end
    end
target_end()

target("video_support")
    set_kind("phony")
    set_default(false)
    add_deps("av")
target_end()
