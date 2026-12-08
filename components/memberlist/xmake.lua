local os_name = is_plat("cross") and get_config("target_os") or get_config("plat")
target("memberlist")
    set_kind("static")
    set_basename("xos_memberlist")
    set_languages("cxx20")
    set_exceptions(os_name == "wasi" and "no-cxx" or "cxx")
    add_includedirs("..", "../..", {public = true})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_files("*.cc")
    add_headerfiles(
        "(address.h)", "(backend-types.h)", "(config.h)", "(event.h)", "(memberlist.h)",
        "(node.h)", "(open-result.h)", "(packet.h)", "(result.h)", "(system-support.h)", "(transport.h)", {prefixdir = "memberlist"})
target_end()

local posix = {
    linux = true, macosx = true, iphoneos = true, appletvos = true,
    applexros = true, xros = true, android = true,
    harmony = true, harmonyos = true, bsd = true, freebsd = true,
    netbsd = true, openbsd = true, dragonfly = true, haiku = true,
    aix = true, solaris = true,
}
if os_name == "windows" or os_name == "mingw" then
    includes("backend/windows/xmake.lua")
elseif posix[os_name] then
    includes("backend/posix/xmake.lua")
else
    includes("backend/portable/xmake.lua")
end
