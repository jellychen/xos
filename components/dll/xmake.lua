local target_os = get_config("target_os")
local function targets_os(...)
    return is_plat(...) or (is_plat("cross") and table.contains({...}, target_os))
end

target("dll")
    set_languages("cxx20")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "components/dll"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    add_includedirs("../..", {public = true})
    add_headerfiles("(error.h)", "(export.h)", "(library.h)", {prefixdir = "components/dll"})
    add_headerfiles("../../common/types/(result.h)", {prefixdir = "common/types"})
    add_files("library.cc")

    if targets_os("windows", "mingw") then
        add_files("backend/windows.cc")
    elseif targets_os("macosx", "iphoneos", "appletvos", "watchos", "applexros") then
        add_files("backend/posix.cc", "backend/darwin-image.cc", "backend/exports-macho.cc")
        add_cxxflags("-fblocks")
    elseif targets_os("linux") then
        add_files("backend/posix.cc", "backend/exports-elf.cc")
        add_defines("_GNU_SOURCE")
        add_syslinks("dl", {public = true})
    elseif targets_os("android", "harmony", "harmonyos", "ohos", "bsd", "freebsd", "netbsd", "openbsd",
                       "dragonfly", "solaris", "aix") then
        add_defines("XOS_DLL_NO_EXPORT_ENUMERATION")
        add_files("backend/posix.cc", "backend/unsupported.cc")
        if targets_os("android", "harmony", "harmonyos", "ohos", "solaris", "aix") then
            add_syslinks("dl", {public = true})
        end
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
    else
        add_files("backend/unsupported.cc")
        add_defines("XOS_DLL_NO_NATIVE_LOADER")
    end
target_end()
