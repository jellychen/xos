if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    target("av_tests")
        set_kind("binary")
        set_default(false)
        add_deps("av", "video_support")
        add_files("av-tests.cc")
        local ffmpeg_root = get_config("audio_ffmpeg_root") or ""
        if ffmpeg_root ~= "" and
           not (is_plat("linux", "bsd") and path.absolute(ffmpeg_root) == "/usr") then
            add_sysincludedirs(path.join(ffmpeg_root, "include"))
        end
        add_tests("av", {timeout = 30})
    target_end()
end
