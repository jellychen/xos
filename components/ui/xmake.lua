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

includes("platform/backend/windows/webview2-runtime.lua")
includes("platform/backend/linux/glib.xmake.lua")

target("ui")
    add_files("system-support.cc")
    add_defines("XOS_UI_DESKTOP")
    add_headerfiles("(system-support.h)", {prefixdir = "ui"})
    add_includedirs("../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_deps("common")
    add_includedirs("..", "view/layout", {public = true})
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

    add_files("platform/*.cc", "builder/*.cc", "builder/xml/*.cc", "i18n/*.cc", "animation/*.cc",
        "attr/*.cc", "renderer/*.cc", "renderer/*/*.cc", "view/*/*.cc", "view/layout/yoga/*.cpp",
        "view/layout/yoga/**/*.cpp")
    add_headerfiles("(platform/*.h)", "(builder/*.h)", "(i18n/*.h)", "(animation/*.h)",
        "(attr/*.h)", "(renderer/*.h)", "(renderer/*/*.h)", "(view/views.h)", "(view/*/*.h)",
        {prefixdir = "ui"})
    add_headerfiles("view/layout/(yoga/**.h)", "view/layout/(yoga/*.h)")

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
        add_files("platform/backend/macos/*.mm")
        add_mxflags("-fobjc-arc", {force = true})
        add_defines("SK_METAL", "XOS_UI_APPKIT")
        add_frameworks("AppKit", "CoreFoundation", "CoreGraphics", "CoreText", "CoreVideo",
            "Foundation", "ImageIO", "IOSurface", "Metal", "QuartzCore", "WebKit", {public = true})
    elseif is_plat("windows") then
        add_files("platform/backend/windows/*.cc")
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_WIN32_WINNT=0x0A00", "SK_GL")
        if has_config("ui_windows_d3d") then
            add_defines("SK_GANESH", "SK_DIRECT3D", "NXR_UI_WINDOWS_D3D", {public = true})
            add_syslinks("d3d12", "d3dcompiler", {public = true})
        end
        add_rules("xos.ui.webview2-runtime")
        add_syslinks("user32", "gdi32", "shcore", "imm32", "dxgi", "dwrite", "ole32", "windowscodecs",
            "oleaut32", "uiautomationcore", "opengl32", "dcomp", {public = true})
    elseif is_plat("linux") then
        add_rules("xos.ui.linux-glib")
        add_files("platform/backend/linux/*.cc", "platform/backend/linux/x11/*.cc",
            "platform/backend/linux/wayland/*.cc")
        add_defines("SK_GL")
        add_syslinks("X11-xcb", "X11", "Xi", "xcb", "xcb-randr", "xcb-present", "xcb-render",
            "wayland-client", "wayland-cursor", "wayland-egl", "xkbcommon", "fontconfig",
            "freetype", "EGL", "GLESv2", "dl", "pthread", "rt", {public = true})
    end
target_end()
