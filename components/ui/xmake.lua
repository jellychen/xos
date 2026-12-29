if os.projectdir() == os.scriptdir() then
    set_project("ui")
end

if not is_plat("macosx", "windows", "linux") then
    -- Keep startup checks usable without linking a window system or desktop Skia.
    target("ui")
        set_kind("static")
        add_files("system-support.cc")
        add_includedirs("../..", "..", {public = true})
        add_headerfiles("(system-support.h)", {prefixdir = "ui"})
        add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
        add_defines("XOS_UI_DISABLE_VIEW_VIDEO_VIEW", {public = true})
    target_end()
    return
end

local skia_root = get_config("skia_root") or ""
local skia_libdir = get_config("skia_libdir") or ""
local expat_root = get_config("ui_expat_root") or ""

if is_plat("windows") and expat_root == "" then
    add_requires("expat")
end

includes("xmake.config.lua")

-- Each entry owns its implementation and lists the Views it needs at link time.
local basic = "controller/basic/"
local extension = "controller/ext/"
local container = "controller/container/"
local x = "x/"
local views = {
    activity_indicator = {{basic .. "activity-indicator"}},
    alert = {{x .. "alert"}, {"button", "dialog", "scroll_view", "svg"}},
    breadcrumb = {{basic .. "breadcrumb"}, {"button", "menu_window"}},
    button = {{basic .. "button", x .. "caption-button", x .. "window-controls"}, {"label"}},
    calendar = {{extension .. "calendar", extension .. "civil-date"}, {"label"}},
    canvas = {{basic .. "canvas"}},
    canvas_board = {{basic .. "canvas-board"}},
    carousel = {{container .. "carousel", container .. "carousel-attributes",
        container .. "carousel-input", container .. "carousel-navigation", container .. "carousel-options"}, {"button"}},
    charts = {{extension .. "charts/charts", extension .. "charts/charts-data", extension .. "charts/chart-plot",
        extension .. "charts/chart-point", extension .. "charts/chart-series", extension .. "charts/chart-item",
        extension .. "charts/chart-slice", extension .. "charts/chart-data-result",
        extension .. "charts/chart-drawing", extension .. "charts/chart-polar", extension .. "charts/chart-network",
        extension .. "charts/chart-node", extension .. "charts/chart-link"}},
    check_box = {{basic .. "check-box"}, {"button"}},
    color_picker = {{x .. "color-picker-window", x .. "color-picker-surface"},
        {"button", "dialog", "text_field"}},
    combo_box = {{basic .. "combo-box"}, {"button", "list_view", "popup"}},
    console = {{extension .. "console", extension .. "console-input"}, {"label", "list_view", "text_field"}},
    date_picker = {{extension .. "date-picker", extension .. "date-picker-editor"},
        {"button", "calendar", "popup", "text_field"}},
    dialog = {{x .. "dialog"}},
    divider = {{basic .. "divider"}},
    double_spin_box = {{basic .. "double-spin-box"}, {"spin_box"}},
    file_picker = {{x .. "file-picker-window", x .. "file-picker-options", x .. "file-picker-filter", x .. "file-picker-places",
        x .. "file-picker-model", x .. "file-picker-art", x .. "file-picker-row", x .. "file-picker-design"},
        {"button", "check_box", "combo_box", "dialog", "image", "list_view", "scroll_view", "svg", "text_field"}},
    gif = {{basic .. "gif"}},
    image = {{basic .. "image"}},
    label = {{basic .. "label"}},
    grid_view = {{container .. "grid-view"}, {"list_view", "label"}},
    list_view = {{container .. "list-model", container .. "list-view", container .. "list-view-accessibility", container .. "recycled-row"}, {"scroll_bar"}},
    lottie = {{extension .. "lottie", extension .. "lottie-animation"}},
    markdown_editor = {{extension .. "markdown-editor"}, {"markdown_view", "sublime_editor"}},
    markdown_view = {{extension .. "markdown-view", extension .. "markdown-parser"}, {"rich_text"}},
    menu_bar = {{}, {"button", "menu_window"}},
    tool_bar = {{}, {"button", "menu_window"}},
    menu_window = {{x .. "menu-window", x .. "menu-item", x .. "menu-style"},
        {"label", "popup", "scroll_view"}},
    message_box = {{x .. "message-box", x .. "message-box-options"}, {"button", "dialog", "scroll_view"}},
    nerion_view = {{extension .. "nerion-view"}},
    notification = {{x .. "notification"}, {"toast"}},
    popup = {{x .. "popup"}},
    progress_bar = {{basic .. "progress-bar"}},
    radio_button = {{basic .. "radio-button"}, {"check_box"}},
    rich_editor = {{extension .. "rich-editor", extension .. "rich-delta-edit"}, {"text_field"}},
    rich_text = {{extension .. "rich-text", extension .. "rich-text-layout"}},
    scroll_bar = {{basic .. "scroll-bar"}},
    scroll_view = {{container .. "scroll-view"}, {"scroll_bar"}},
    segmented_control = {{basic .. "segmented-control"}, {"button"}},
    slider = {{basic .. "slider"}, {"progress_bar"}},
    spin_box = {{basic .. "spin-box", basic .. "spin-box-editor", basic .. "decimal-units"},
        {"text_field"}},
    split_pane = {{container .. "split-pane"}},
    split_view = {{container .. "split-view"}, {"split_pane"}},
    stacked_view = {{container .. "stacked-view"}},
    sublime_editor = {{extension .. "sublime-editor", extension .. "sublime-editor-theme",
        extension .. "cpp-syntax"}, {"text_field"}},
    svg = {{basic .. "svg"}},
    switch = {{basic .. "switch"}, {"check_box"}},
    table_view = {{container .. "table-view", container .. "table-cell", container .. "table-viewport", container .. "table-sort", container .. "table-paint", container .. "table-input",
        container .. "table-edit"}, {"label", "text_field", "scroll_bar"}},
    tab_page = {{container .. "tab-page"}},
    tab_view = {{container .. "tab-view"}, {"button", "tab_page"}},
    toast = {{x .. "toast", x .. "toast-art"}, {"button", "svg", "progress_bar"}},
    text_field = {{basic .. "text-field", basic .. "text-edit-state", basic .. "text-block-layout", basic .. "text-block-preedit",
        basic .. "text-word-navigation"}, {"scroll_bar"}},
    tree_table_view = {{container .. "tree-table-view"}, {"table_view", "tree_view"}},
    tree_view = {{container .. "tree-view", container .. "tree-model", container .. "tree-visibility", container .. "tree-disclosure",
        container .. "tree-transaction", container .. "tree-selection"}, {"label", "list_view"}},
    video_view = {{basic .. "video-view", basic .. "video-playback-status"}},
    web_view = {{extension .. "web", extension .. "web-navigation-delegate"}},
}

-- A per-build allowlist keeps small apps independent of the full SDK build.
-- Resolve prerequisites before selecting sources and public feature macros.
local requested = get_config("ui_views") or ""
local selected = {}
-- Xmake exposes raise() in target callbacks, not in the description scope.
local view_error
local function select_view(name)
    if selected[name] or view_error then return end
    if not views[name] then
        view_error = "Unknown --ui_views entry: " .. name
        return
    end
    selected[name] = true
    for _, dependency in ipairs(views[name][2] or {}) do
        select_view(dependency)
    end
end
if requested ~= "" then
    local names = requested:split(",")
    if #names == 0 then view_error = "--ui_views requires at least one view" end
    for _, name in ipairs(names) do select_view(name:trim()) end
end

XOS_UI_ENABLED_VIEWS = {}
local function enables_view(name)
    if XOS_UI_ENABLED_VIEWS[name] == nil then
        local enabled = (requested == "" or selected[name] == true) and XOS_UI_VIEWS[name] == true and
            (name ~= "video_view" or has_config("ui_video")) and
            (name ~= "nerion_view" or XOS_BUILD_UI_NERION == true)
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

includes("backend/platform/windows/webview2-runtime.lua")
includes("backend/platform/linux/glib.xmake.lua")

rule("xos.ui.sdk")
    after_install(function (target)
        import("core.base.option")
        if not target:is_static() or not target:installdir() or option.get("headers") == false or
            option.get("libraries") == false then
            return
        end
        local dest = path.join(target:libdir(), "cmake", "XOSUI")
        local archives = {}
        local function interface(lib, key)
            return table.concat(table.wrap(lib:get(key, {interface = true})), ";")
        end
        local syslinks = interface(target, "syslinks")
        local frameworks = interface(target, "frameworks")
        for _, name in ipairs({"flexbox-layouter", "clipboard", "rof", "zlib"}) do
            local dep = target:dep(name)
            if dep then
                table.insert(archives, path.filename(dep:targetfile()))
                syslinks = syslinks .. ";" .. interface(dep, "syslinks")
                frameworks = frameworks .. ";" .. interface(dep, "frameworks")
            end
        end
        local fields = {
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), dest)),
            ARCHIVE = path.filename(target:targetfile()),
            ARCHIVES = table.concat(archives, ";"),
            WEBVIEW2_LOADER = target:data("xos.ui.webview2-loader") and "WebView2Loader.dll" or "",
            LINKS = interface(target, "links"),
            SYSLINKS = syslinks,
            FRAMEWORKS = frameworks,
            DEFINES = interface(target, "defines")
        }
        local input = path.join(target:scriptdir(), "cmake", "XOSUIConfig.cmake.in")
        os.mkdir(dest)
        io.writefile(path.join(dest, "XOSUIConfig.cmake"), (io.readfile(input):gsub("@([A-Z0-9_]+)@", fields)))
    end)
    after_uninstall(function (target)
        if target:installdir() then
            os.tryrm(path.join(target:libdir(), "cmake", "XOSUI", "XOSUIConfig.cmake"))
        end
    end)
rule_end()

target("ui")
    add_rules("xos.ui.sdk")
    add_installfiles("README.md", "component-api.md", "commercial-checks.md", "product-goals.md",
        "developer-tools.md", "optimization.md",
        {prefixdir = "share/nxr-ui/docs"})
    add_installfiles("tools/(skia/README.md)", "tools/(skia/windows-d3d12.gn)", "tools/(skia/m159-msvc-14.33.patch)",
        {prefixdir = "share/nxr-ui/docs/tools"})
    add_installfiles("tools/pack-skia.py", {prefixdir = "share/nxr-ui/docs/tools"})
    add_files("system-support.cc")
    add_defines("XOS_UI_DESKTOP")
    if has_config("ui_onetbb") then
        add_defines("XOS_UI_HAS_ONETBB")
    end
    add_headerfiles("(system-support.h)", {prefixdir = "ui"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    if has_config("ui_dead_strip") and is_mode("release") then
        if is_plat("windows") then
            -- Keep the normal Release optimization level. Discard unused COMDAT sections at link time.
            add_cxflags("/Gy", "/Gw", "/GF", {tools = {"cl", "clang_cl"}})
            add_ldflags("/OPT:REF", "/INCREMENTAL:NO", {public = true, tools = {"link", "lld_link"}})
        elseif is_plat("macosx") then
            add_ldflags("-Wl,-dead_strip", {public = true})
        elseif is_plat("linux") then
            add_cxflags("-ffunction-sections", "-fdata-sections")
            add_ldflags("-Wl,--gc-sections", {public = true})
        end
    end
    add_deps("common")
    if XOS_BUILD_UI_ROF then
        add_deps("rof")
        add_defines("XOS_UI_HAS_ROF", {public = true})
    end
    add_deps("flexbox-layouter", {public = true})
    if enabled.nerion_view then
        add_deps("nerion", {public = true})
        local vk_headers = get_config("vulkan_headers") or ""
        add_sysincludedirs(vk_headers ~= "" and vk_headers or path.join(skia_root, "include/third_party/vulkan"))
        add_defines("XOS_UI_HAS_NERION", {public = true})
    end
    if enabled.video_view then
        add_defines("XOS_UI_HAS_VIDEO", {public = true})
        add_deps("av", {public = true})
        if not XOS_AV_TARGET.stub and is_plat("windows", "linux") then
            local use_egl = not (is_plat("windows") and has_config("ui_d3d12_only"))
            if use_egl then
                add_defines("XOS_UI_VIDEO_EGL")
                add_files("backend/platform/video/gl-video-importer.cc")
            end
            if has_config("ui_vulkan") then
                add_defines("XOS_UI_VIDEO_VULKAN")
                add_files("backend/platform/video/vulkan-video-importer.cc")
            end
            if is_plat("windows") then
                if use_egl then
                    add_files("backend/platform/windows/video/angle-video-importer.cc")
                end
                if has_config("ui_windows_d3d") then
                    add_defines("XOS_UI_VIDEO_D3D")
                    add_files("backend/platform/windows/video/d3d-video-importer.cc")
                end
            else
                add_files("backend/platform/linux/video/dma-buf-importer.cc")
                local ffmpeg = get_config("audio_ffmpeg_root") or ""
                if ffmpeg ~= "" and path.absolute(ffmpeg) ~= "/usr" then
                    add_sysincludedirs(path.join(ffmpeg, "include"))
                end
            end
        end
    end
    if enabled.rich_editor and XOS_BUILD_UI_CLIPBOARD then
        add_deps("clipboard")
        add_defines("XOS_UI_RICH_CLIPBOARD")
    end
    add_includedirs(".", "..", {public = true})
    add_sysincludedirs(skia_root, {public = true})
    -- The inline SkPath accessors must have exactly the same layout as the binary.
    local layout = get_config("ui_skia_path") or "auto"
    local ninja = path.join(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"),
                            "obj", "skia.ninja")
    on_load(function (target)
        if skia_root == "" then
            raise("Set --skia_root to a Skia SDK with the SVG, Skottie and desktop font modules.")
        end
        if target:is_plat("windows") and has_config("ui_d3d12_only") and
           (not has_config("ui_windows_d3d") or has_config("ui_vulkan")) then
            raise("--ui_d3d12_only=y requires --ui_windows_d3d=y and --ui_vulkan=n")
        end
        if view_error then raise("%s", view_error) end
        for name, _ in pairs(selected) do
            if not enabled[name] then
                raise("--ui_views cannot enable %s with the current component configuration", name)
            end
        end
        local flags = os.isfile(ninja) and io.readfile(ninja) or ""
        if layout == "pathdata" or (layout == "auto" and flags:find("-DSK_HIDE_PATH_EDIT_METHODS", 1, true)) then
            target:add("defines", "SK_HIDE_PATH_EDIT_METHODS", {public = true})
        end
        -- Ganesh changes its class layout. The SDK and all consumers must agree.
        if flags:find("-DSK_ENABLE_OPTIMIZE_SIZE", 1, true) then
            target:add("defines", "SK_ENABLE_OPTIMIZE_SIZE", {public = true})
        end
    end)
    add_linkdirs(skia_libdir ~= "" and skia_libdir or path.join(skia_root, "lib"), {public = true})
    local ui_skia_libs = get_config("ui_skia_libs") or ""
    if ui_skia_libs ~= "" then
        add_links(ui_skia_libs:split(","), {public = true})
    end
    add_links(get_config("skia_libs"):split(","), {public = true})

    if has_config("ui_vulkan") and is_plat("windows", "linux") then
        local vulkan_headers = get_config("vulkan_headers") or ""
        add_files("backend/platform/vulkan-swapchain.cc")
        add_defines("NXR_UI_VULKAN", {public = true})
        add_defines("SK_GANESH", "SK_VULKAN")
        add_sysincludedirs(vulkan_headers ~= "" and vulkan_headers
            or path.join(skia_root, "include/third_party/vulkan"))
    end

    for _, flag in ipairs(view_flags) do
        add_defines(flag, {public = true})
    end

    add_files("assets/*.cc", "backend/*.cc", "builder/*.cc|rich-text-xml.cc", "builder/xml/*.cc", "intl/*.cc", "view/animation/*.cc",
        "view/attr/*.cc", "view/model/*.cc", "renderer/*.cc", "renderer/*/*.cc", "view/base/*.cc",
        "view/controller/container/sliding-pane.cc")
    add_headerfiles("(ui.h)", "(assets/*.h)", "(backend/*.h)", "(builder/*.h)", "(intl/*.h)", "(view/animation/*.h)",
        "(view/attr/*.h)", "(view/model/*.h)", "(renderer/*.h)", "(renderer/text/*.h)", "(renderer/tile/*.h)", "(view/views.h)", "(view/base/*.h)",
        "(view/controller/container/sliding-pane.h)",
        {prefixdir = "ui"})
    if enabled.video_view then
        add_headerfiles("(renderer/video/*.h)", {prefixdir = "ui"})
    end
    for _, file in ipairs(view_files) do
        local stem = "view/" .. file
        if os.isfile(path.join(os.scriptdir(), stem .. ".cc")) then
            add_files(stem .. ".cc")
        end
        if os.isfile(path.join(os.scriptdir(), stem .. ".h")) then
            add_headerfiles("(" .. stem .. ".h)", {prefixdir = "ui"})
        end
    end
    if enabled.tool_bar or enabled.menu_bar then
        add_files("view/controller/basic/command-bar.cc")
        add_headerfiles("(view/controller/basic/command-bar.h)", "(view/controller/basic/tool-bar.h)",
            "(view/controller/basic/menu-bar.h)", {prefixdir = "ui"})
    end
    if enabled.segmented_control or enabled.breadcrumb then
        add_headerfiles("(view/controller/basic/choice-items.h)", {prefixdir = "ui"})
    end
    if enabled.message_box or enabled.alert then
        add_headerfiles("(view/x/dialog-panel.h)", {prefixdir = "ui"})
    end
    if enabled.dialog or enabled.toast then
        add_headerfiles("(view/x/dialog-theme.h)", {prefixdir = "ui"})
    end
    if enabled.rich_editor or enabled.rich_text then
        add_files("view/controller/ext/rich-delta.cc", "view/controller/ext/rich-line-style.cc",
            "view/controller/ext/rich-document.cc")
        add_headerfiles("(view/controller/ext/rich-delta.h)",
            "(view/controller/ext/rich-line-style.h)",
            "(view/controller/ext/rich-document.h)",
            "(view/controller/ext/rich-text-layout-request.h)",
            "(view/controller/ext/rich-text-run.h)",
            "(view/controller/ext/rich-strings.h)", {prefixdir = "ui"})
    end
    if enabled.rich_text then
        add_files("builder/rich-text-xml.cc")
    end
    if enabled.markdown_view then
        add_files("view/controller/ext/markdown-syntax.cc", "view/controller/ext/markdown-inline.cc",
            "view/controller/ext/markdown-entities.cc")
        add_headerfiles("(view/controller/ext/markdown-style.h)", {prefixdir = "ui"})
    end
    if enabled.list_view or enabled.text_field then
        add_files("view/controller/container/list-row-heights.cc")
        add_headerfiles("(view/controller/container/list-row-heights.h)", {prefixdir = "ui"})
    end
    if enabled.tree_view then
        add_headerfiles("(view/controller/container/tree-node.h)", "(view/controller/container/tree-edit.h)",
            "(view/controller/container/tree-scroll-options.h)", "(view/controller/container/tree-search-options.h)",
            {prefixdir = "ui"})
    end
    if enabled.list_view or enabled.scroll_view or enabled.text_field then
        add_files("view/controller/container/scroll-motion.cc")
        add_headerfiles("(view/controller/container/scroll-motion.h)", {prefixdir = "ui"})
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
        add_files("backend/platform/macos/*.mm|appkit-web-*.mm|metal-renderer.mm")
        add_mxflags("-fobjc-arc", {force = true})
        add_defines("XOS_UI_APPKIT")
        if has_config("ui_macos_metal") then
            add_files("backend/platform/macos/metal-renderer.mm")
            if enabled.video_view then
                add_files("backend/platform/macos/video/metal-video-importer.mm")
            end
            add_defines("SK_METAL", "NXR_UI_APPKIT_METAL")
        end
        add_frameworks("AppKit", "CoreFoundation", "CoreGraphics", "CoreText", "CoreVideo",
            "Foundation", "ImageIO", "IOSurface", "Metal", "QuartzCore", {public = true})
        if enabled.notification then
            add_frameworks("UserNotifications", {public = true})
        end
        if enabled.web_view then
            add_files("backend/platform/macos/appkit-web-*.mm")
            add_frameworks("WebKit", {public = true})
        end
    elseif is_plat("windows") then
        add_files("backend/platform/windows/*.cc|win32-web-view.cc")
        add_cxxflags("/utf-8", {tools = {"cl", "clang_cl"}})
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00")
        if has_config("ui_d3d12_only") then
            add_defines("NXR_UI_D3D12_ONLY")
            remove_files("backend/platform/windows/angle-renderer.cc", "backend/platform/windows/win32-angle-api.cc")
        else
            add_defines("SK_GL")
        end
        if has_config("ui_windows_d3d") then
            add_defines("SK_GANESH", "SK_DIRECT3D", "NXR_UI_WINDOWS_D3D", {public = true})
            local nerion_backend = (get_config("nerion_backends") or "auto"):trim():lower()
            if enabled.nerion_view and nerion_backend == "d3d12" then
                -- The packaged NerionView can borrow only the explicitly selected device API.
                add_defines("NXR_UI_D3D12_ONLY")
            end
            add_syslinks("d3d12", "d3dcompiler", {public = true})
        end
        if enabled.web_view then
            add_files("backend/platform/windows/win32-web-view.cc")
            add_syslinks("d3d11", {public = true})
            add_rules("xos.ui.webview2-runtime")
        end
        add_syslinks("user32", "gdi32", "shcore", "imm32", "dxgi", "dwrite", "ole32", "windowscodecs",
            "oleaut32", "uiautomationcore", "opengl32", "dcomp", "dwmapi", "shell32", "advapi32", {public = true})
        if enabled.notification then
            add_syslinks("windowsapp", {public = true})
        end
        if enabled.file_picker then
            add_syslinks("uuid", {public = true})
        end
    elseif is_plat("linux") then
        add_rules("xos.ui.linux-glib")
        add_files("backend/platform/linux/*.cc|wpe-*.cc", "backend/platform/linux/x11/*.cc",
            "backend/platform/linux/wayland/*.cc")
        if enabled.web_view then
            add_files("backend/platform/linux/wpe-*.cc")
        end
        add_defines("SK_GL")
        add_syslinks("X11-xcb", "X11", "Xi", "xcb", "xcb-randr", "xcb-present", "xcb-sync", "xcb-render",
            "wayland-client", "wayland-cursor", "wayland-egl", "xkbcommon", "fontconfig",
            "freetype", "EGL", "GLESv2", "dl", "pthread", "rt", {public = true})
    end
target_end()

-- The standalone adapter shares only the native event shell at runtime. Its window owns no UI renderer.
if XOS_BUILD_UI_NERION and is_plat("macosx", "windows", "mingw", "linux") then
    target("nerion_desktop")
        set_kind("static")
        set_languages("cxx20")
        add_deps("ui", "nerion", {public = true})
        add_files("../nerion/platform/shell/*.cc")
        if is_plat("macosx") then
            add_files("../nerion/platform/shell/macos/*.mm")
            add_mxflags("-fobjc-arc", {force = true})
        elseif is_plat("linux") then
            add_files("../nerion/platform/shell/linux/*.cc")
        else
            add_files("../nerion/platform/shell/windows/*.cc")
        end
        add_headerfiles("../nerion/(platform/shell/*.h)", {prefixdir = "nerion"})
    target_end()
end

if has_config("ui_scripter") then
    target("ui_scripter")
        set_kind("static")
        set_languages("cxx20")
        set_exceptions("cxx")
        add_deps("ui", "interpreter", {public = true})
        add_defines("XOS_UI_SCRIPTER=1", {public = true})
        add_files("scripter/*.cc")
        add_headerfiles("(scripter/session.h)", {prefixdir = "components/ui"})
    target_end()
end
