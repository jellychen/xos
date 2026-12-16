target("pocket_folder")
    set_kind("binary")
    set_languages("cxx20")
    add_includedirs("../..")
    add_deps("ui", "strata", "xcom", "common", "seal", "crypto", "store")
    add_files("app.cc", "biz/**.cc", "interaction/**.cc", "platform/indicator.cc", "platform/caption.cc")
    if not is_plat("macosx") then
        add_files("platform/media.cc")
        if XOS_POCKET_AV then
            add_deps("av", "audio")
            add_defines("XOS_POCKET_AV")
            set_exceptions("cxx")
        end
    end
    if not is_plat("windows") then
        add_files("platform/posix.cc")
    end
    if is_plat("macosx") then
        if has_config("strata_mount") then
            add_deps("strata_fskit")
        end
        add_files("platform/macos/*.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("AppKit", "ServiceManagement", "UniformTypeIdentifiers", "ImageIO", "CoreGraphics", "AVFoundation", "CoreMedia", "CoreVideo", "CoreImage")
    elseif is_plat("windows") then
        add_files("platform/windows/*.cc")
        add_syslinks("shell32", "ole32", "comdlg32", "user32", "gdi32", "advapi32", "uuid")
        add_ldflags("/SUBSYSTEM:WINDOWS", {tools = "link", force = true})
        add_ldflags("-mwindows", "-municode", {tools = {"gxx", "clangxx"}, force = true})
        add_cxxflags("/utf-8", {tools = "cl"})
    else
        add_files("platform/linux/*.cc")
        add_deps("platform")
    end
    after_build(function (target)
        os.cp(path.join(os.projectdir(), "app/pocket-folder/assets"), target:targetdir())
    end)
target_end()

if is_plat("macosx") then
    target("pocket_folder_dmg")
        set_kind("phony")
        set_default(false)
        add_deps("pocket_folder")
        on_build(function (target)
            local script = path.join(os.projectdir(), "app/pocket-folder/platform/macos/dmg.py")
            local build = path.absolute(target:dep("pocket_folder"):targetdir())
            os.execv("python3", {script, build, "--force"})
        end)
    target_end()
end
