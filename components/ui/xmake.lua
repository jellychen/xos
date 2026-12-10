if not is_plat("macosx", "windows", "linux") then
    raise("The UI module requires macOS, Windows, or Linux.")
end

local skia_root = get_config("skia_root")
local skia_libdir = get_config("skia_libdir") or ""
local expat_root = get_config("ui_expat_root") or ""
if not skia_root or skia_root == "" then
    raise("Set --skia_root to a Skia SDK with the SVG, Skottie and desktop font modules.")
end

if is_plat("windows") and expat_root == "" then
    add_requires("expat")
end

includes("xmake.config.lua")

-- Each entry owns its implementation and lists the Views it needs at link time.
local basic = "controller/basic/"
local advanced = "controller/advanced/"
local container = "container/"
local views = {
    activity_indicator = {{basic .. "activity-indicator"}},
    button = {{basic .. "button"}, {"label"}},
    calendar = {{advanced .. "calendar", advanced .. "civil-date"}, {"label"}},
    canvas = {{basic .. "canvas"}},
    canvas_board = {{basic .. "canvas-board"}},
    check_box = {{basic .. "check-box"}, {"button"}},
    color_picker = {{advanced .. "color-picker-window", advanced .. "color-picker-surface"},
        {"button", "dialog", "text_field"}},
    combo_box = {{basic .. "combo-box"}, {"button", "list_view", "popup"}},
    console = {{advanced .. "console", advanced .. "console-input"}, {"label", "list_view", "text_field"}},
    date_picker = {{advanced .. "date-picker", advanced .. "date-picker-editor"},
        {"button", "calendar", "popup", "text_field"}},
    dialog = {{container .. "dialog"}},
    divider = {{basic .. "divider"}},
    double_spin_box = {{basic .. "double-spin-box"}, {"spin_box"}},
    image = {{basic .. "image"}},
    label = {{basic .. "label"}},
    list_view = {{container .. "list-view", container .. "list-view-accessibility"}, {"scroll_bar"}},
    lottie = {{advanced .. "lottie", advanced .. "lottie-animation"}},
    markdown_editor = {{advanced .. "markdown-editor"}, {"markdown_view", "sublime_editor"}},
    markdown_view = {{advanced .. "markdown-view", advanced .. "markdown-parser"}, {"rich_text"}},
    menu_window = {{container .. "menu-window", container .. "menu-item", container .. "menu-style"},
        {"label", "popup", "scroll_view"}},
    message_box = {{advanced .. "message-box", advanced .. "message-box-options"}, {"button", "dialog"}},
    popup = {{container .. "popup"}},
    progress_bar = {{basic .. "progress-bar"}},
    radio_button = {{basic .. "radio-button"}, {"check_box"}},
    rich_editor = {{advanced .. "rich-editor", advanced .. "rich-delta-edit"}, {"text_field"}},
    rich_text = {{advanced .. "rich-text", advanced .. "rich-text-layout"}},
    scroll_bar = {{basic .. "scroll-bar"}},
    scroll_view = {{container .. "scroll-view"}, {"scroll_bar"}},
    slider = {{basic .. "slider"}},
    spin_box = {{basic .. "spin-box", basic .. "spin-box-editor", basic .. "decimal-units"},
        {"text_field"}},
    split_pane = {{container .. "split-pane"}},
    split_view = {{container .. "split-view"}, {"split_pane"}},
    stacked_view = {{container .. "stacked-view"}},
    sublime_editor = {{advanced .. "sublime-editor", advanced .. "sublime-editor-theme",
        advanced .. "cpp-syntax"}, {"text_field"}},
    svg = {{basic .. "svg"}},
    switch = {{basic .. "switch"}, {"check_box"}},
    tab_page = {{container .. "tab-page"}},
    tab_view = {{container .. "tab-view"}, {"button", "tab_page"}},
    text_field = {{basic .. "text-field", basic .. "text-block-layout", basic .. "text-block-preedit",
        basic .. "text-word-navigation"}, {"scroll_bar"}},
    video_view = {{basic .. "video-view", basic .. "video-playback-status"}},
    web_view = {{advanced .. "web", advanced .. "web-navigation-delegate"}},
}

XOS_UI_ENABLED_VIEWS = {}
local function enables_view(name)
    if XOS_UI_ENABLED_VIEWS[name] == nil then
        local enabled = XOS_UI_VIEWS[name] == true and
            (name ~= "video_view" or has_config("ui_video"))
        if enabled then
            for _, dependency in ipairs(views[name][2] or {}) do
                if not enables_view(dependency) then
                    enabled = false
                    break
                end
            end
        end
        XOS_UI_ENABLED_VIEWS[name] = enabled
    end
    return XOS_UI_ENABLED_VIEWS[name]
end

local view_files = {}
local view_flags = {}
for name, definition in pairs(views) do
    if enables_view(name) then
        for _, file in ipairs(definition[1]) do
            table.insert(view_files, file)
        end
    else
        table.insert(view_flags, "XOS_UI_DISABLE_VIEW_" .. name:upper())
    end
end
table.sort(view_flags)
table.sort(view_files)

local enabled = XOS_UI_ENABLED_VIEWS

includes("platform/backend/windows/webview2-runtime.lua")
includes("platform/backend/linux/glib.xmake.lua")

target("ui")
    add_files("system-support.cc")
    add_defines("XOS_UI_DESKTOP")
    if has_config("ui_onetbb") then
        add_defines("XOS_UI_HAS_ONETBB")
    end
    add_headerfiles("(system-support.h)", {prefixdir = "ui"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_deps("common")
    if enabled.video_view then
        add_deps("av", {public = true})
    end
    if enabled.rich_editor and XOS_BUILD_UI_CLIPBOARD then
        add_deps("clipboard")
        add_defines("XOS_UI_RICH_CLIPBOARD")
    end
    add_includedirs(".", "..", "view/layout", {public = true})
    add_sysincludedirs(skia_root, {public = true})
    add_linkdirs(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"), {public = true})
    local ui_skia_libs = get_config("ui_skia_libs") or ""
    if ui_skia_libs ~= "" then
        add_links(ui_skia_libs:split(","), {public = true})
    end
    add_links(get_config("skia_libs"):split(","), {public = true})

    if has_config("ui_vulkan") and is_plat("windows", "linux") then
        local vulkan_headers = get_config("vulkan_headers") or ""
        add_files("platform/backend/vulkan-swapchain.cc")
        add_defines("NXR_UI_VULKAN", {public = true})
        add_defines("SK_GANESH", "SK_VULKAN")
        add_sysincludedirs(vulkan_headers ~= "" and vulkan_headers
            or path.join(skia_root, "include/third_party/vulkan"))
    end

    for _, flag in ipairs(view_flags) do
        add_defines(flag, {public = true})
    end

    add_files("platform/*.cc", "builder/*.cc|rich-text-xml.cc", "builder/xml/*.cc", "i18n/*.cc", "animation/*.cc",
        "attr/*.cc", "renderer/*.cc", "renderer/*/*.cc", "view/base/*.cc",
        "view/layout/yoga/*.cpp", "view/layout/yoga/**/*.cpp")
    add_headerfiles("(platform/*.h)", "(builder/*.h)", "(i18n/*.h)", "(animation/*.h)",
        "(attr/*.h)", "(renderer/*.h)", "(renderer/*/*.h)", "(view/views.h)", "(view/base/*.h)",
        "(view/layout/*.h)", {prefixdir = "ui"})
    add_headerfiles("view/layout/(yoga/**.h)", "view/layout/(yoga/*.h)")
    for _, file in ipairs(view_files) do
        local stem = "view/" .. file
        if os.isfile(path.join(os.scriptdir(), stem .. ".cc")) then
            add_files(stem .. ".cc")
        end
        if os.isfile(path.join(os.scriptdir(), stem .. ".h")) then
            add_headerfiles("(" .. stem .. ".h)", {prefixdir = "ui"})
        end
    end
    if enabled.rich_editor or enabled.rich_text then
        add_files("view/controller/advanced/rich-delta.cc", "view/controller/advanced/rich-line-style.cc",
            "view/controller/advanced/rich-document.cc")
        add_headerfiles("(view/controller/advanced/rich-delta.h)",
            "(view/controller/advanced/rich-line-style.h)",
            "(view/controller/advanced/rich-document.h)",
            "(view/controller/advanced/rich-text-layout-request.h)",
            "(view/controller/advanced/rich-text-run.h)",
            "(view/controller/advanced/rich-strings.h)", {prefixdir = "ui"})
    end
    if enabled.rich_text then
        add_files("builder/rich-text-xml.cc")
    end
    if enabled.markdown_view then
        add_files("view/controller/advanced/markdown-syntax.cc", "view/controller/advanced/markdown-inline.cc",
            "view/controller/advanced/markdown-entities.cc")
        add_headerfiles("(view/controller/advanced/markdown-style.h)", {prefixdir = "ui"})
    end
    if enabled.list_view or enabled.text_field then
        add_files("view/container/list-row-heights.cc")
        add_headerfiles("(view/container/list-row-heights.h)", {prefixdir = "ui"})
    end
    if enabled.list_view or enabled.scroll_view or enabled.text_field then
        add_files("view/container/scroll-motion.cc")
        add_headerfiles("(view/container/scroll-motion.h)", {prefixdir = "ui"})
    end

    if expat_root ~= "" then
        add_sysincludedirs(path.join(expat_root, "include"))
        add_linkdirs(path.join(expat_root, "lib"), {public = true})
        add_links("expat", {public = true})
    elseif is_plat("windows") then
        add_packages("expat", {public = true})
    else
        add_syslinks("expat", {public = true})
    end

    if is_plat("macosx") then
        add_files("platform/backend/macos/*.mm|appkit-web-*.mm|metal-renderer.mm")
        add_mxflags("-fobjc-arc", {force = true})
        add_defines("XOS_UI_APPKIT")
        if has_config("ui_macos_metal") then
            add_files("platform/backend/macos/metal-renderer.mm")
            add_defines("SK_METAL", "NXR_UI_APPKIT_METAL")
        end
        add_frameworks("AppKit", "CoreFoundation", "CoreGraphics", "CoreText", "CoreVideo",
            "Foundation", "ImageIO", "IOSurface", "Metal", "QuartzCore", {public = true})
        if enabled.web_view then
            add_files("platform/backend/macos/appkit-web-*.mm")
            add_frameworks("WebKit", {public = true})
        end
    elseif is_plat("windows") then
        add_files("platform/backend/windows/*.cc|win32-web-view.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00", "SK_GL")
        if has_config("ui_windows_d3d") then
            add_defines("SK_GANESH", "SK_DIRECT3D", "NXR_UI_WINDOWS_D3D", {public = true})
            add_syslinks("d3d12", "d3dcompiler", {public = true})
        end
        if enabled.web_view then
            add_files("platform/backend/windows/win32-web-view.cc")
            add_rules("xos.ui.webview2-runtime")
        end
        add_syslinks("user32", "gdi32", "shcore", "imm32", "dxgi", "dwrite", "ole32", "windowscodecs",
            "oleaut32", "uiautomationcore", "opengl32", "dcomp", "dwmapi", "shell32", {public = true})
    elseif is_plat("linux") then
        add_rules("xos.ui.linux-glib")
        add_files("platform/backend/linux/*.cc|wpe-*.cc", "platform/backend/linux/x11/*.cc",
            "platform/backend/linux/wayland/*.cc")
        if enabled.web_view then
            add_files("platform/backend/linux/wpe-*.cc")
        end
        add_defines("SK_GL")
        add_syslinks("X11-xcb", "X11", "Xi", "xcb", "xcb-randr", "xcb-present", "xcb-render",
            "wayland-client", "wayland-cursor", "wayland-egl", "xkbcommon", "fontconfig",
            "freetype", "EGL", "GLESv2", "dl", "pthread", "rt", {public = true})
    end
target_end()
