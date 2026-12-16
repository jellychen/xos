if os.projectdir() == os.scriptdir() then
    set_project("ipc")
end

local platform = get_config("plat") or os.host()
local target_os = get_config("target_os") or ""
if is_plat("cross") then
    platform = target_os ~= "" and target_os or "generic"
elseif is_plat("bsd") and target_os ~= "" then
    platform = target_os
end
platform = platform:lower():gsub("[%s_/%-]", "")
local function targets(...)
    return table.contains({...}, platform)
end

local wasi = targets("wasi") or (is_plat("cross", "wasm") and
    (target_os == "wasi" or table.contains(table.wrap(get_config("toolchain")), "wasi")))
local sunos = targets("solaris", "illumos", "sunos")
local optional = sunos or targets("bsd", "aix", "haiku", "cygwin", "msys")
local windows = targets("windows", "mingw")
local pthread = targets("linux", "freebsd", "netbsd", "openbsd", "dragonfly", "dragonflybsd")
local apple = targets("darwin", "macos", "macosx", "ios", "iphoneos", "ipados", "watchos",
    "tvos", "appletvos", "visionos", "xros", "applexros")
local mobile = targets("android", "wearos", "ohos", "harmony", "harmonyos", "openharmony",
    "harmonyosopenharmony")
local stub = has_config("ipc_stub") or wasi or not (windows or pthread or apple or mobile or optional)

if optional and not stub then
    option("ipc_posix_native")
        set_showmenu(false)
        set_languages("cxx20")
        add_cxxflags("-fexceptions")
        if sunos then
            add_syslinks("socket")
        end
        if targets("haiku") then
            add_syslinks("network")
        else
            add_syslinks("pthread")
        end
        on_check(function (option)
            import("lib.detect.check_cxxsnippets")
            local source = io.readfile(path.join(os.scriptdir(), "backend/posix-check.cc.in"))
            local available = check_cxxsnippets(source, {target = option})
            option:enable(available)
        end)
    option_end()
end

target("ipc")
    add_files("system-support.cc")
    add_headerfiles("(system-support.h)", {prefixdir = "ipc"})
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", "../..", {public = true})
    add_files("async-request.cc", "channel.cc", "listener.cc", "text-server.cc",
        "backend/posix.cc", "backend/windows.cc", "backend/unsupported.cc")
    add_headerfiles("(ipc.h)", "(async-request.h)", "(channel.h)", "(endpoint.h)", "(listener.h)",
        "(result.h)", "(text-server.h)", {prefixdir = "ipc"})
    add_headerfiles("../../common/(time/deadline.h)", "../../common/(types/result.h)",
        {prefixdir = "common"})
    add_installfiles("(README.md)", {prefixdir = "share/xos/ipc"})
    if stub or (optional and not has_config("ipc_posix_native")) then
        add_defines("XOS_IPC_FORCE_UNSUPPORTED")
        if wasi then
            add_cxxflags("-fno-exceptions", {public = true})
        end
    else
        set_exceptions("cxx")
        if windows then
            add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
            add_syslinks("advapi32", {public = true})
        elseif optional then
            add_defines("XOS_IPC_PROBED_POSIX")
            add_options("ipc_posix_native", {public = true})
        elseif pthread then
            add_syslinks("pthread", {public = true})
        end
    end
target_end()
