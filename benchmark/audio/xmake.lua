target("audio_support_tests")
    set_kind("binary")
    set_default(false)
    add_deps("audio")
    add_files("tests/support-tests.cc")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    add_tests("playback", {timeout = 10})
target_end()

if XOS_AV_TARGET.stub then
    return
end

target("audio_playback_smoke")
    set_kind("binary")
    set_default(false)
    add_deps("audio")
    add_files("tests/playback-smoke-test.cc")
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
        add_tests("offline", {timeout = 15})
        add_tests("local_file", {runargs = {"--file"}, timeout = 15})
    end
target_end()

if is_plat("macosx", "linux", "windows", "mingw", "bsd") then
    target("audio_cloud_play")
        set_kind("binary")
        set_default(false)
        add_deps("audio")
        add_files("samples/cloud-play.cc")
    target_end()

    target("audio_quick_play")
        set_kind("binary")
        set_default(false)
        add_deps("audio")
        add_files("samples/quick-play.cc")
    target_end()

    target("audio_tests")
        set_kind("binary")
        set_default(false)
        add_deps("audio")
        add_files("tests/audio-tests.cc")
        add_tests("audio")
    target_end()

    target("audio_http_test")
        set_kind("phony")
        set_default(false)
        add_deps("audio_tests", "audio_playback_smoke")
        on_run(function (target)
            local python = os.getenv("AUDIO_TEST_PYTHON") or
                           (is_host("windows") and "python" or "python3")
            os.execv(python, {path.join(target:scriptdir(), "tests", "http-audio-test.py"),
                             path.absolute(target:dep("audio_tests"):targetfile()), "--smoke",
                             path.absolute(target:dep("audio_playback_smoke"):targetfile())})
        end)
    target_end()

    target("audio_device_tests")
        set_kind("binary")
        set_default(false)
        add_deps("audio")
        add_files("tests/audio-device-tests.cc")
        add_tests("recovery", {timeout = 15})
    target_end()
end
