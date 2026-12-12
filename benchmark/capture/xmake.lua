local ffmpeg_root = get_config("capture_ffmpeg_root") or ""
if ffmpeg_root == "" then
    ffmpeg_root = get_config("audio_ffmpeg_root") or ""
end

local profile = XOS_CAPTURE_TARGET
if not profile.encoding then
    target("capture_tests")
        set_kind("binary")
        set_default(false)
        add_deps("capture")
        add_files("tests/capture-unsupported.cc")
        if profile.stub then
            add_defines("XOS_CAPTURE_STUB")
        elseif profile.desktop and profile.system ~= "windows" then
            add_defines("XOS_CAPTURE_OPTIONAL_DISPLAY")
        end
        add_tests("capture", {timeout = 15})
    target_end()
elseif profile.desktop or profile.system == "macos" then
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

if not profile.stub and profile.system ~= "watchos" then
    target("capture_pixel_tests")
        set_kind("binary")
        set_default(false)
        add_deps("capture")
        add_files("tests/pixel-tests.cc")
        add_tests("pixels", {timeout = 15})
    target_end()

    target("capture_pixel_benchmark")
        set_kind("binary")
        set_default(false)
        add_deps("capture")
        add_files("tests/pixel-benchmark.cc")
    target_end()
end

target("capture_probe")
    set_kind("binary")
    set_default(false)
    add_deps("capture")
    add_files("tests/capture-probe.cc")
    if profile.stub then
        add_defines("XOS_CAPTURE_STUB")
    elseif profile.apple then
        add_defines("XOS_CAPTURE_APPLE")
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
target_end()

if is_plat("android") and not profile.stub then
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
