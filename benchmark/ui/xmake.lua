if not is_plat("macosx", "windows", "linux") then
    target("ui_video_support_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("tests/video-unsupported.cc")
        add_tests("support")
    target_end()
    return
end

includes("motion.lua")

if has_config("ui_scripter") then
    for name, source in pairs({ui_js = "samples/script/main.cc", ui_scripter_tests = "tests/scripter.cc"}) do
        target(name)
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            set_exceptions("cxx")
            add_deps("ui_scripter")
            add_files(source)
            if name == "ui_scripter_tests" then add_tests("script") end
        target_end()
    end
end

target("ui_update_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    add_deps("ui")
    add_files("tests/updates.cc", "tests/model-tests.cc", "tests/table-tests.cc", "tests/tree-table-tests.cc", "tests/grid-tests.cc", "tests/command-bar-tests.cc", "tests/render-parity.cc")
    add_tests("updates")
target_end()

local function has_views(...)
    for _, name in ipairs({...}) do
        if not XOS_UI_ENABLED_VIEWS[name] then
            return false
        end
    end
    return true
end

if has_views("list_view", "label") then
    target("ui_stability_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("tests/stability.cc")
    target_end()
end

if has_views("label", "text_field", "button", "check_box") then
    target("ui_studio")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        if is_plat("windows") then add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}}) end
        add_files("samples/studio/main.cc", "samples/design/png-proof.cc")
        add_tests("studio", {runargs = {"--check"}})
    target_end()
    for _, name in ipairs({"ui_quick_start", "ui_layout_tests"}) do
        target(name)
            set_kind("binary")
            set_default(false)
            set_languages("cxx20")
            add_deps("ui")
            add_defines('UI_PROFILE_DIRECTORY="' ..
                path.join(os.scriptdir(), "samples", "quick-start"):gsub("\\", "/") .. '"')
            add_installfiles("samples/quick-start/(profile.xml)", {prefixdir = "share/nxr-ui/quick-start"})
            if name == "ui_quick_start" then
                add_files("samples/quick-start/main.cc")
            else
                add_files("tests/layout-parity.cc")
                add_tests("layout-parity")
            end
        target_end()
    end
end

local all_views = true
for name, enabled in pairs(XOS_UI_ENABLED_VIEWS) do
    all_views = all_views and (name == "video_view" or name == "nerion_view" or enabled)
end

if has_views("activity_indicator", "button", "check_box", "divider", "label",
    "list_view", "lottie", "slider", "svg", "switch", "text_field") then
    target("ui_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/main.cc")
        add_defines('NXR_UI_SAMPLE_DIRECTORY="' ..
            path.join(os.scriptdir(), "samples", "assets"):gsub("\\", "/") .. '"')
        add_installfiles("samples/assets/(layout.xml)", "samples/assets/(theme.xml)",
            "samples/assets/(demo-strings.xml)", "samples/assets/(*.svg)", "samples/assets/(pulse.json)",
            {prefixdir = "share/nxr-ui/demo"})
    target_end()
end

if is_plat("linux") then
    target("ui_x11_clock_probe")
        set_kind("binary")
        set_default(false)
        add_files("tests/x11-present-clock.cc")
        add_syslinks("xcb-present", "xcb")
    target_end()
end

if has_views("label", "text_field") then
    target("ui_text_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/large-editor.cc")
    target_end()
end

if has_views("rich_editor", "button", "combo_box", "label", "color_picker") then
    target("ui_rich_editor_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/rich-editor.cc", "samples/design/png-proof.cc")
        add_defines('NXR_UI_RICH_EDITOR_IMAGE="' ..
            path.join(os.scriptdir(), "samples", "chat", "assets", "coast.jpg"):gsub("\\", "/") .. '"')
        add_defines('NXR_UI_COLOR_PICKER_STRINGS="' ..
            path.join(os.scriptdir(), "samples", "assets", "color-picker-strings.xml"):gsub("\\", "/") .. '"')
    target_end()
end

if has_views("console") then
    target("ui_console")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/console.cc")
    target_end()
end

if has_views("sublime_editor") then
    target("ui_sublime_editor")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/sublime-editor.cc")
        add_defines('NXR_UI_EDITOR_THEME="' ..
            path.join(os.scriptdir(), "samples", "sublime-editor-theme.json"):gsub("\\", "/") .. '"')
    target_end()
end

if has_views("button", "text_field", "web_view") then
    target("ui_web_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/web/main.cc")
    target_end()
end

if all_views then
    target("ui_component_costs")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("tests/component-costs.cc", "samples/gallery/catalog.cc",
            "samples/gallery/chart-specimens.cc", "samples/gallery/table-specimen.cc", "samples/gallery/command-specimen.cc", "samples/gallery/grid-specimen.cc", "samples/gallery/gallery.cc")
        add_defines('NXR_UI_GALLERY_DIRECTORY="' ..
            path.join(os.scriptdir(), "samples", "gallery"):gsub("\\", "/") .. '"')
    target_end()

    target("ui_gallery")
        set_kind("binary")
        set_default(false)
        if is_plat("windows") then
            add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}})
        end
        add_deps("ui")
        add_files("samples/gallery/*.cc", "samples/design/png-proof.cc")
        add_defines('NXR_UI_GALLERY_DIRECTORY="' ..
            path.join(os.scriptdir(), "samples", "gallery"):gsub("\\", "/") .. '"')
        add_installfiles("samples/gallery/(*.xml)", "samples/gallery/(*.svg)", "samples/gallery/(*.md)",
            {prefixdir = "share/nxr-ui/gallery"})
        add_installfiles("samples/gallery/(markdown-theme-pack/*.xml)",
            {prefixdir = "share/nxr-ui/gallery"})
        add_installfiles("samples/assets/(mark.svg)", "samples/assets/(pulse.json)",
            "samples/assets/(gif-demo.gif)", "samples/assets/(color-picker-strings.xml)",
            {prefixdir = "share/nxr-ui/assets"})
        add_installfiles("samples/chat/assets/(coast.jpg)", {prefixdir = "share/nxr-ui/chat/assets"})
        add_tests("gallery", {runargs = {"--check"}})
    target_end()
end

if has_views("button", "combo_box", "image", "scroll_view", "svg", "text_field") then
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
end

if has_views("canvas", "image", "label", "svg") then
    target("ui_figma")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/figma/*.cc", "samples/design/png-proof.cc")
        if is_plat("macosx") then
            add_files("samples/figma/*.mm")
            add_mxflags("-fobjc-arc", {force = true})
        end
        add_defines('NXR_UI_FIGMA_ASSETS="' ..
            path.join(os.scriptdir(), "samples", "figma", "assets"):gsub("\\", "/") .. '"')
        add_tests("artboards", {runargs = {"--check"}})
    target_end()
end

if has_views("button", "image", "list_view", "svg", "text_field") then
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
        add_installfiles("samples/chat/assets/(**)", {prefixdir = "share/nxr-ui/chat/assets"})
        add_tests("chat", {runargs = {"--check"}})
        add_tests("chat-stress", {runargs = {"--benchmark"}})
    target_end()
end

if has_views("list_view", "rich_text") then
    target("ui_rich_text_benchmark")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("tests/rich-text-benchmark.cc")
    target_end()
end

if has_views("button", "web_view") then
    target("ui_webview_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_defines("XOS_UI_STANDALONE_WEBVIEW_TEST")
        add_files("tests/native-web-view.cc")
        if is_plat("windows") then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00")
        elseif is_plat("linux") then
            add_files("tests/x11-webview-input.cc")
            add_syslinks("Xtst")
        end
    target_end()
end

if all_views then
    target("ui_tests")
        set_kind("binary")
        set_default(false)
        if is_plat("windows") then
            add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}})
        end
        add_deps("ui")
        add_files("tests/ui-tests.cc", "tests/asset-tests.cc", "tests/dense-paint-benchmark.cc", "tests/list-height-benchmark.cc",
            "tests/large-editor-native.cc", "tests/native-web-view.cc", "tests/gif-view-tests.cc",
            "tests/tree-view-tests.cc", "tests/charts-tests.cc")
        add_defines('NXR_UI_MARKDOWN_SAMPLE_DIRECTORY="' ..
            path.join(os.scriptdir(), "samples", "gallery"):gsub("\\", "/") .. '"')
        add_defines('NXR_UI_SUBLIME_THEME_PACKAGE="' ..
            path.join(os.scriptdir(), "samples", "sublime-editor-theme.json"):gsub("\\", "/") .. '"')
        if is_plat("windows") then
            add_installfiles("tests/(win32-resize-pixels.py)", {prefixdir = "share/nxr-ui/tests"})
        end
        add_installfiles("tests/(quick-package.py)", "tests/(release-check.py)", "tests/(webview-release.py)",
            {prefixdir = "share/nxr-ui/tests"})
        if is_plat("macosx") then
            add_files("tests/appkit-*.mm")
            add_mxflags("-fobjc-arc", {force = true})
        elseif is_plat("windows") then
            add_files("tests/win32-*.cc")
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00")
        elseif is_plat("linux") then
            add_rules("xos.ui.linux-glib")
            add_files("tests/x11-input.cc", "tests/x11-webview-input.cc", "tests/wayland-input.cc", "tests/wayland-configure-client.cc")
            add_files("tests/wayland-ime-client.cc", "tests/egl-recovery.cc", "tests/linux-event-poll.cc")
            add_syslinks("Xtst")
            add_ldflags("-Wl,--wrap=eglMakeCurrent", "-Wl,--wrap=eglSwapBuffers",
                "-Wl,--wrap=xcb_present_notify_msc_checked", {force = true})
            add_tests("linux-event-poll", {runargs = {"--linux-event-poll"}})
        end
        add_tests("ui")
    target_end()
end

if is_plat("linux") and has_views("web_view") then
    target("ui_wpe_frame_test")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_rules("xos.ui.linux-glib")
        add_files("tests/wpe-frame-test.cc")
    target_end()
end

if has_views("nerion_view", "button", "slider", "label") then
    target("ui_samba_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("samples/samba/main.cc")
        if is_plat("windows") then
            add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}})
        end
    target_end()
end

if has_views("nerion_view") then
    target("ui_nerion_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_files("tests/nerion/*.cc")
        add_tests("window-clock", {runargs = {"window"}})
        add_tests("layered-clock", {runargs = {"layered"}})
        if is_plat("windows") and has_config("ui_windows_d3d") and NXR_FEATURES and NXR_FEATURES.d3d12 then
            add_tests("d3d12-viewport", {runargs = {"d3d12"}})
            if (get_config("nerion_backends") or "auto"):trim():lower() == "d3d12" then
                add_tests("d3d12-window", {runargs = {"d3d12-window"}})
                add_tests("d3d12-layered", {runargs = {"d3d12-layered"}})
            end
        end
        local angle = get_config("angle_headers") or ""
        if angle ~= "" then
            add_sysincludedirs(angle)
        end
        local vk = get_config("vulkan_headers") or ""
        add_sysincludedirs(vk ~= "" and vk or path.join(get_config("skia_root"), "include/third_party/vulkan"))
        if is_plat("macosx") and has_config("ui_macos_metal") then
            add_files("tests/nerion/metal.mm")
            add_defines("NERION_TEST_APPKIT_METAL")
            add_mxflags("-fobjc-arc", {force = true})
            add_tests("metal", {runargs = {"metal"}})
        end
        if get_config("vulkan") == true or get_config("vulkan") == "y" then
            add_tests("vulkan", {runargs = {"vulkan"}})
        end
    target_end()
end

if not has_views("video_view") then
    target("ui_video_support_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        add_defines("XOS_TEST_VIDEO_DISABLED")
        add_files("tests/video-unsupported.cc")
        add_tests("disabled")
    target_end()
elseif XOS_AV_TARGET.stub then
    target("ui_video_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui", "av")
        add_defines("XOS_TEST_VIDEO_VIEW")
        add_files("tests/video-unsupported.cc")
        add_tests("unsupported", {timeout = 10})
    target_end()
elseif has_views("video_view") then
    target("ui_video_tests")
        set_kind("binary")
        set_default(false)
        add_deps("ui", "av")
        add_files("tests/video-view-tests.cc")
        if is_plat("macosx") and has_config("ui_macos_metal") then
            add_files("tests/video-metal.mm")
            add_defines("XOS_TEST_VIDEO_METAL", "SK_METAL")
            add_mxflags("-fobjc-arc", {force = true})
        end
        local ffmpeg_root = get_config("audio_ffmpeg_root") or ""
        if ffmpeg_root ~= "" and not (is_plat("linux") and path.absolute(ffmpeg_root) == "/usr") then
            add_sysincludedirs(path.join(ffmpeg_root, "include"))
        end
        add_tests("video", {timeout = 25})
    target_end()

    target("ui_video_http_test")
        set_kind("phony")
        set_default(false)
        add_deps("ui_video_tests")
        on_run(function (target)
            local python = os.getenv("UI_TEST_PYTHON") or (is_host("windows") and "python" or "python3")
            os.execv(python, {path.join(target:scriptdir(), "tests", "video-view-http-test.py"),
                path.absolute(target:dep("ui_video_tests"):targetfile())})
        end)
    target_end()
end

if not XOS_AV_TARGET.stub and has_views("video_view", "button", "label", "slider") then
    target("ui_video_demo")
        set_kind("binary")
        set_default(false)
        add_deps("ui")
        if is_plat("windows") then add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}}) end
        add_files("samples/video.cc", "samples/design/png-proof.cc")
        add_defines('NXR_UI_VIDEO_DIRECTORY="' ..
            path.join(os.scriptdir(), "samples", "video"):gsub("\\", "/") .. '"')
        add_installfiles("samples/video/(afterglow.mp4)", {prefixdir = "share/nxr-ui/video"})
    target_end()
end

if XOS_BUILD_UI_NERION and is_plat("macosx", "windows", "mingw", "linux") then
    target("nerion_desktop_tests")
        set_kind("binary")
        set_default(false)
        add_deps("nerion_desktop")
        add_files("tests/desktop-window/*.cc")
        add_tests("exclusive-window")
        if is_plat("windows") and NXR_FEATURES and NXR_FEATURES.d3d12 then
            add_tests("d3d12-exclusive", {runargs = {"d3d12"}})
        end
    target_end()
end
