local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("clipboard")
    set_xmakever("3.0.0")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Name the target OS for a generic cross compiler")
    option_end()
end

includes("options.lua")

local target_os = get_config("target_os")
local function targets(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

local backend = get_config("clipboard_backend") or "auto"
local unix = targets("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris",
    "illumos", "haiku", "aix", "hurd")
local wasi = targets("wasi") or table.contains(table.wrap(get_config("toolchain")), "wasi")

target("clipboard")
    set_kind(XOS_POCKET_SHARED and "shared" or "static")
    set_languages("cxx20")
    add_cxxflags("/utf-8", {tools = "cl"})
    set_exceptions(wasi and "no-cxx" or "cxx")
    add_includedirs("../..", {public = true})
    add_files("async-queue.cc", "clipboard.cc", "data.cc", "system-support.cc",
        "../../common/strings/utf8.cc")
    add_headerfiles("(clipboard.h)", "(data.h)", "(host.h)", "(system-support.h)",
        {prefixdir = "components/clipboard"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
    if unix then
        add_syslinks("pthread", {public = true})
    end

    if backend == "auto" and targets("macosx", "macos", "iphoneos", "ios", "applexros", "xros", "visionos") then
        add_defines("XOS_CLIPBOARD_SYSTEM", "XOS_CLIPBOARD_NATIVE_DISPATCH")
        add_files("backend/apple.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("ImageIO", "CoreGraphics", {public = true})
        if targets("macosx", "macos") then
            add_defines("XOS_CLIPBOARD_APPKIT", "XOS_CLIPBOARD_DRAG")
            add_files("backend/appkit-drag.mm", {mxxflags = "-fobjc-arc"})
            add_headerfiles("(appkit-drag.h)", {prefixdir = "components/clipboard"})
            add_frameworks("AppKit", {public = true})
        else
            add_files("backend/uikit-drag.mm", {mxxflags = "-fobjc-arc"})
            add_headerfiles("(uikit-drag.h)", {prefixdir = "components/clipboard"})
            add_frameworks("UIKit", {public = true})
        end
    elseif backend == "auto" and targets("windows", "mingw") then
        add_files("backend/windows.cc", "backend/windows-drag-data.cc", "backend/windows-drag-source.cc",
            "backend/windows-drop-target.cc")
        add_headerfiles("(win32-drag.h)", {prefixdir = "components/clipboard"})
        add_defines("XOS_CLIPBOARD_SYSTEM", "XOS_CLIPBOARD_DRAG", "WIN32_LEAN_AND_MEAN", "NOMINMAX")
        add_syslinks("user32", "shell32", "shlwapi", "ole32", "uuid", "comctl32", {public = true})
    elseif backend == "auto" and not wasi and targets("wasm", "emscripten") then
        add_files("backend/web.cc", "backend/web-drag.cc")
        add_headerfiles("(web-drag.h)", {prefixdir = "components/clipboard"})
        add_defines("XOS_CLIPBOARD_SYSTEM")
        add_ldflags("-lembind", "-sASYNCIFY", {public = true, force = true})
    elseif backend == "auto" and targets("android") then
        add_files("backend/android.cc", "backend/android-dispatch.cc", "backend/unsupported.cc")
        add_headerfiles("(android.h)", {prefixdir = "components/clipboard"})
        add_syslinks("android", {public = true})
    elseif backend == "auto" and targets("harmony", "harmonyos", "ohos") then
        add_files("backend/harmony.cc")
        add_headerfiles("(harmony-drag.h)", {prefixdir = "components/clipboard"})
        add_defines("XOS_CLIPBOARD_HARMONY")
        add_syslinks("dl", {public = true})
    elseif backend == "auto" and unix then
        on_load(function (target)
            local gtk
            if not target:is_cross() or os.getenv("PKG_CONFIG_SYSROOT_DIR") then
                local find_package = import("lib.detect.find_package")
                gtk = find_package("pkgconfig::gtk4", {system = true, external = true})
            end
            if gtk then
                target:add("files", path.join(target:scriptdir(), "backend/linux.cc"),
                    path.join(target:scriptdir(), "backend/linux-content.cc"),
                    path.join(target:scriptdir(), "backend/linux-drag.cc"))
                target:add("headerfiles", path.join(target:scriptdir(), "(linux-drag.h)"),
                    {prefixdir = "components/clipboard"})
                target:add("defines", "XOS_CLIPBOARD_SYSTEM", "XOS_CLIPBOARD_DRAG", "XOS_CLIPBOARD_NATIVE_DISPATCH")
                target:add("sysincludedirs", gtk.sysincludedirs or gtk.includedirs or {}, {public = true})
                target:add("linkdirs", gtk.linkdirs or {}, {public = true})
                target:add("links", gtk.links or {}, {public = true})
            else
                target:add("files", path.join(target:scriptdir(), "backend/unsupported.cc"))
            end
        end)
    else
        add_files("backend/unsupported.cc")
    end
target_end()

if standalone then
    includes("../../benchmark/clipboard/xmake.lua")
end
