local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("file-selector")
    add_rules("mode.debug", "mode.release")
    option("target_os")
        set_default("")
        set_showmenu(true)
        set_description("Target operating system for cross compilation")
    option_end()
    includes("../../common/platform.lua")
end

option("file_selector_backend")
    set_default("auto")
    set_values("auto", "native", "generic")
    set_showmenu(true)
    set_description("Prefer the platform picker (native) or rely on application dialogs (generic)")
option_end()

local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
local system = platform.system
local native = get_config("file_selector_backend") ~= "generic"
local portal = table.contains({"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly",
    "solaris", "cygwin"}, system)

target("file-selector")
    set_kind("static")
    set_languages("cxx20")
    set_exceptions(system == "wasi" and "no-cxx" or "cxx")
    add_cxxflags("/utf-8", {tools = "cl"})
    add_includedirs("../..", {public = true})
    add_headerfiles("(file-selector.h)", "(options.h)", "(system-support.h)",
        {prefixdir = "components/file-selector"})
    add_headerfiles("../../common/types/(result.h)", "../../common/types/(system-support.h)",
        {prefixdir = "common/types"})
    add_files("file-selector.cc", "system-support.cc", "../../common/strings/utf8.cc")
    if native and system == "macos" then
        add_defines("XOS_FILE_SELECTOR_MODAL")
        add_files("platform/macos.mm", {mxxflags = "-fobjc-arc"})
        add_frameworks("AppKit", {public = true})
    elseif native and platform.windows then
        add_defines("XOS_FILE_SELECTOR_MODAL", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_files("platform/windows.cc")
        add_syslinks("user32", "shell32", "ole32", "uuid", {public = true})
    elseif native and portal then
        add_defines("XOS_FILE_SELECTOR_MODAL")
        add_files("platform/portal/*.cc")
        if system == "solaris" then
            add_syslinks("socket", {public = true})
        end
    else
        add_files("platform/unsupported.cc")
        if native and (system == "ios" or system == "visionos") then
            add_defines("XOS_FILE_SELECTOR_UIKIT")
            add_files("platform/uikit.mm", {mxxflags = "-fobjc-arc"})
            add_frameworks("UIKit", "UniformTypeIdentifiers", {public = true})
        end
    end
    before_build(function (target)
        os.mkdir(target:dependir())
    end)
target_end()

if standalone and os.isfile(path.join(os.scriptdir(), "../../benchmark/file-selector/xmake.lua")) then
    includes("../../benchmark/file-selector/xmake.lua")
end
