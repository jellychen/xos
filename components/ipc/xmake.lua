local cross_os = is_plat("cross") and get_config("target_os") or nil
local sunos = is_plat("solaris", "illumos") or table.contains({"solaris", "illumos", "sunos"}, cross_os)

if sunos and not has_config("ipc_stub") then
    option("ipc_sunos_native")
        set_showmenu(false)
        add_cxxincludes("sys/file.h", "ucred.h")
        add_cxxfuncs("flock", "getpeerucred")
        add_defines("XOS_IPC_SUNOS_NATIVE")
        add_syslinks("socket")
    option_end()
end

target("ipc")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "ipc"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_ipc")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_files("async-request.cc", "channel.cc", "listener.cc", "text-server.cc",
        "backend/posix.cc", "backend/windows.cc", "backend/unsupported.cc")
    add_headerfiles("(ipc.h)", "(async-request.h)", "(channel.h)", "(endpoint.h)", "(listener.h)",
        "(result.h)", "(text-server.h)", {prefixdir = "ipc"})
    add_headerfiles("../../common/(time/deadline.h)", "../../common/(types/result.h)",
        {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/ipc"})
    if is_plat("wasi") or cross_os == "wasi" then
        add_cxxflags("-fno-exceptions", {public = true})
    else
        set_exceptions("cxx")
    end
    if is_plat("linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris", "illumos")
        or table.contains({"linux", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris",
            "illumos", "sunos"}, cross_os) then
        add_syslinks("pthread", {public = true})
    end
    if has_config("ipc_stub") or is_plat("uwp") then
        add_defines("XOS_IPC_FORCE_UNSUPPORTED")
    elseif is_plat("windows", "mingw") or table.contains({"windows", "mingw"}, cross_os) then
        add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("advapi32", {public = true})
    elseif sunos then
        add_options("ipc_sunos_native", {public = true})
    end
target_end()
