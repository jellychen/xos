local ffmpeg_root = get_config("capture_ffmpeg_root") or ""
if ffmpeg_root == "" then
    ffmpeg_root = get_config("audio_ffmpeg_root") or ""
end

if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    target("capture_tests")
        set_kind("binary")
        set_default(false)
        add_deps("capture")
        add_files("tests/capture-tests.cc")
        if ffmpeg_root ~= "" then
            add_sysincludedirs(path.join(ffmpeg_root, "include"))
        end
        add_tests("capture", {timeout = 15})
    target_end()
end

target("capture_probe")
    set_kind("binary")
    set_default(false)
    add_deps("capture")
    add_files("tests/capture-probe.cc")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()

if is_plat("android") then
    target("capture_android_probe")
        set_kind("shared")
        set_default(false)
        set_runtimes("c++_shared")
        add_deps("capture")
        add_defines("NXR_CAPTURE_ANDROID_PROBE")
        add_files("tests/capture-probe.cc")
        add_syslinks("log")
    target_end()
end
