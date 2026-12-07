target("ipc")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "ipc"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_basename("xos_ipc")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_files("channel.cc", "listener.cc")
    add_headerfiles("(ipc.h)", "(channel.h)", "(endpoint.h)", "(listener.h)", "(result.h)",
        {prefixdir = "ipc"})
    add_headerfiles("../../common/(time/deadline.h)", "../../common/(types/result.h)",
        {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/ipc"})
    if is_plat("wasi") or (is_plat("cross") and get_config("target_os") == "wasi") then
        add_cxxflags("-fno-exceptions", {public = true})
    end
    if has_config("ipc_stub") then
        add_files("backend/unsupported.cc")
    elseif is_plat("windows", "mingw") then
        add_files("backend/windows.cc")
        add_defines("XOS_IPC_NATIVE", "NOMINMAX", "WIN32_LEAN_AND_MEAN")
        add_syslinks("advapi32", {public = true})
    elseif is_plat("macosx", "linux") then
        add_defines("XOS_IPC_NATIVE")
        add_files("backend/posix.cc")
    else
        add_files("backend/unsupported.cc")
    end
target_end()
