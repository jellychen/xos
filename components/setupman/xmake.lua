if os.projectdir() == os.scriptdir() then
    set_project("setupman")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
    includes("../ini/xmake.lua")
end

if not is_plat("windows", "macosx", "linux") then
    return
end

add_requires("miniz 2.2.0", "stb 2026.03.18")

local function setupman_binary()
    set_kind("binary")
    set_languages("cxx20")
    set_exceptions("cxx")
    add_packages("miniz")
    add_deps("ini")
    add_defines("MINIZ_NO_ZLIB_COMPATIBLE_NAMES")
    add_files("paths.cc")
    if is_plat("windows") then
        add_files("windows/editor.cc", "windows/artwork.cc", "windows/shell.cc")
        add_syslinks("user32", "comctl32", "imm32", "gdi32", "gdiplus", "shell32",
                     "ole32", "uuid", "dwmapi")
        add_defines("UNICODE", "_UNICODE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_cxxflags("/utf-8", {tools = "cl"})
    end
end

if is_plat("windows") then
    target("setupman-wizard")
        setupman_binary()
        add_includedirs(".")
        add_files("windows/wizard.cc", "windows/install.cc", "windows/notices.rc")
        add_ldflags("/subsystem:windows", {tools = "link", force = true})
    target_end()
end

target("setupman")
    setupman_binary()
    add_packages("stb")
    add_files("main.cc", "quick.cc", "package.cc", "icon.cc", "archive.cc", "macos.cc", "debian.cc")
    if is_plat("windows") then
        add_deps("setupman-wizard", {inherit = false})
        add_files("windows/icon.cc", "windows/maker.cc")
        add_syslinks("comdlg32")
    end
target_end()

if os.projectdir() == os.scriptdir() then
    includes("../../benchmark/setupman/xmake.lua")
end
