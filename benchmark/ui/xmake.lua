target("ui_demo")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/main.cc")
    add_defines('NXR_UI_SAMPLE_DIRECTORY="' ..
        path.join(os.scriptdir(), "samples", "assets"):gsub("\\", "/") .. '"')
target_end()

if is_plat("linux") then
    target("ui_x11_clock_probe")
        set_kind("binary")
        set_default(false)
        add_files("tests/x11-present-clock.cc")
        add_syslinks("xcb-present", "xcb")
    target_end()
end

target("ui_text_demo")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/large-editor.cc")
target_end()

target("ui_console")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/console.cc")
target_end()

target("ui_sublime_editor")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/sublime-editor.cc")
    add_defines('NXR_UI_EDITOR_THEME="' ..
        path.join(os.scriptdir(), "samples", "sublime-editor-theme.xml"):gsub("\\", "/") .. '"')
target_end()

target("ui_web_demo")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/web/main.cc")
target_end()

target("ui_gallery")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/gallery/*.cc", "samples/design/png-proof.cc")
    add_defines('NXR_UI_GALLERY_DIRECTORY="' ..
        path.join(os.scriptdir(), "samples", "gallery"):gsub("\\", "/") .. '"')
    add_tests("gallery", {runargs = {"--check"}})
target_end()

target("ui_design_preview")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/design/main.cc", "samples/design/png-proof.cc")
    add_files("samples/design/dashboard/dashboard.cc")
    add_defines('NXR_UI_DESIGN_ASSETS="' ..
        path.join(os.scriptdir(), "samples", "design", "assets"):gsub("\\", "/") .. '"')
    add_defines('NXR_UI_FIGMA_DASHBOARD="' ..
        path.join(os.scriptdir(), "samples", "design", "dashboard"):gsub("\\", "/") .. '"')
target_end()

target("ui_chat_demo")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("samples/chat/*.cc")
    if is_plat("macosx") then
        add_files("samples/chat/*.mm")
        add_mxflags("-fobjc-arc", {force = true})
    end
    add_defines('NXR_UI_CHAT_ASSETS="' ..
        path.join(os.scriptdir(), "samples", "chat", "assets"):gsub("\\", "/") .. '"')
    add_tests("chat", {runargs = {"--check"}})
    add_tests("chat-stress", {runargs = {"--benchmark"}})
target_end()

target("ui_tests")
    set_kind("binary")
    set_default(false)
    add_deps("ui")
    add_files("tests/ui-tests.cc", "tests/dense-paint-benchmark.cc", "tests/list-height-benchmark.cc",
        "tests/large-editor-native.cc", "tests/native-web-view.cc")
    if is_plat("macosx") then
        add_files("tests/appkit-*.mm")
        add_mxflags("-fobjc-arc", {force = true})
    elseif is_plat("windows") then
        add_files("tests/win32-*.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00")
    elseif is_plat("linux") then
        add_rules("xos.ui.linux-glib")
        add_files("tests/x11-input.cc", "tests/wayland-input.cc", "tests/wayland-configure-client.cc")
        add_files("tests/wayland-ime-client.cc", "tests/egl-recovery.cc", "tests/linux-event-poll.cc")
        add_syslinks("Xtst")
        add_ldflags("-Wl,--wrap=eglMakeCurrent", "-Wl,--wrap=eglSwapBuffers",
            "-Wl,--wrap=xcb_present_notify_msc_checked", {force = true})
        add_tests("linux-event-poll", {runargs = {"--linux-event-poll"}})
    end
    add_tests("ui")
target_end()

if is_plat("linux") then
    target("ui_wpe_frame_test")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_rules("xos.ui.linux-glib")
        add_files("tests/wpe-frame-test.cc")
    target_end()
end
