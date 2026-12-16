if is_plat("macosx") then
    target("pocket_folder_import")
        set_kind("binary")
        set_default(false)
        set_languages("cxx20")
        set_exceptions("cxx")
        add_includedirs("../..")
        add_deps("ui", "strata", "common")
        add_files("finder-import.cc", "../../app/pocket-folder/platform/posix.cc")
        add_files("../../app/pocket-folder/platform/macos/desktop-import.mm",
                  "../../app/pocket-folder/platform/macos/desktop-folder.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("Foundation")
    target_end()
end

target("pocket_folder_tests")
    set_kind("binary")
    set_default(false)
    set_languages("cxx20")
    set_exceptions("cxx")
    add_includedirs("../..")
    add_deps("ui", "strata", "xcom", "common", "seal", "crypto", "store")
    add_files("main.cc", "mounted.cc", "../../app/pocket-folder/biz/**.cc",
        "../../app/pocket-folder/interaction/shared/*.cc",
        "../../app/pocket-folder/interaction/files/file-row.cc",
        "../../app/pocket-folder/interaction/files/file-icon.cc",
        "../../app/pocket-folder/platform/indicator.cc", "../../app/pocket-folder/platform/caption.cc")
    if is_plat("macosx") then
        add_files("native-window.mm", "resize.mm", "../../app/pocket-folder/platform/macos/*.mm", {mxxflags = "-fobjc-arc"})
        for _, page in ipairs({"main", "plans", "workspaces", "history", "mounts", "doctor", "settings", "disks", "dialog"}) do
            add_files("../../app/pocket-folder/interaction/" .. page .. "/*.cc")
        end
        add_files("../../app/pocket-folder/interaction/files/files.cc", "../../app/pocket-folder/interaction/files/actions.cc",
            "../../app/pocket-folder/interaction/files/media-preview.cc",
            "../../app/pocket-folder/interaction/files/preview.cc", "../../app/pocket-folder/interaction/files/inspector.cc")
        add_frameworks("AppKit", "IOSurface", "QuartzCore", "ServiceManagement", "UniformTypeIdentifiers", "ImageIO", "CoreGraphics", "AVFoundation", "CoreMedia", "CoreVideo", "CoreImage", "CoreFoundation")
    elseif is_plat("windows") then
        add_files("../../app/pocket-folder/platform/windows/desktop.cc", "../../app/pocket-folder/platform/windows/runtime.cc")
        add_syslinks("shell32", "ole32", "user32", "gdi32", "advapi32", "uuid")
        add_cxxflags("/utf-8", {tools = "cl"})
    else
        add_files("../../app/pocket-folder/platform/linux/*.cc")
        add_deps("platform")
    end
    if not is_plat("windows") then
        add_files("../../app/pocket-folder/platform/posix.cc")
    end
    after_build(function (target)
        os.cp(path.join(os.projectdir(), "app/pocket-folder/assets"), target:targetdir())
    end)
target_end()
