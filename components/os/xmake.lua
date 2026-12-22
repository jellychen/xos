local standalone = os.projectdir() == os.scriptdir()
if standalone then
    set_project("os")
    set_xmakever("3.0.0")
    set_languages("cxx20")
    add_rules("mode.debug", "mode.release")
end

option("os_backend")
    set_default("detect")
    set_showmenu(true)
    set_values("detect", "generic", "windows", "macos", "ios", "ipados", "tvos", "watchos", "visionos",
        "linux", "android", "wearos", "harmonyos", "bsd", "freebsd", "netbsd", "openbsd", "dragonfly", "solaris",
        "aix", "haiku", "cygwin", "emscripten", "wasi")
    set_description("OS backend directory (auto selects from the target platform)")
option_end()

local wasi_toolchain = is_plat("wasm", "cross") and
    (get_config("target_os") == "wasi" or
     table.contains(table.wrap(get_config("toolchain")), "wasi"))
local backend = get_config("os_backend") or "detect"
if backend == "detect" then
    if is_plat("windows", "mingw") then
        backend = "windows"
    elseif is_plat("macosx") then
        backend = "macos"
    elseif is_plat("iphoneos") then
        backend = "ios"
    elseif is_plat("appletvos") then
        backend = "tvos"
    elseif is_plat("watchos") then
        backend = "watchos"
    elseif is_plat("applexros") then
        backend = "visionos"
    elseif is_plat("cygwin", "msys") then
        backend = "cygwin"
    elseif is_plat("linux", "android", "solaris", "haiku") then
        for _, platform in ipairs({"linux", "android", "solaris", "haiku"}) do
            if is_plat(platform) then
                backend = platform
                break
            end
        end
    elseif is_plat("harmony") then
        backend = "harmonyos"
    elseif is_plat("bsd") then
        backend = "bsd"
    elseif wasi_toolchain then
        backend = "wasi"
    elseif is_plat("wasm") then
        backend = "emscripten"
    else
        local target_os = get_config("target_os")
        local cross_profiles = {
            aix = "aix", android = "android", appletvos = "tvos", applexros = "visionos",
            bsd = "bsd", cygwin = "cygwin", dragonfly = "dragonfly", emscripten = "emscripten",
            freebsd = "freebsd", haiku = "haiku", harmony = "harmonyos", harmonyos = "harmonyos",
            ios = "ios", ipados = "ipados", iphoneos = "ios", linux = "linux", macos = "macos", macosx = "macos",
            mingw = "windows", msys = "cygwin", netbsd = "netbsd", openbsd = "openbsd",
            ohos = "harmonyos", solaris = "solaris", tvos = "tvos", visionos = "visionos",
            watchos = "watchos", wearos = "wearos", windows = "windows"
        }
        backend = cross_profiles[target_os] or "generic"
    end
end

local use_wasi_runtime = backend == "wasi" or (backend == "generic" and wasi_toolchain)
local android = backend == "android" or backend == "wearos"
local uikit = backend == "ios" or backend == "ipados" or backend == "tvos" or backend == "visionos"
local apple = backend == "macos" or backend == "watchos" or uikit
local desktop_portal = backend == "linux" or backend == "bsd" or backend == "freebsd" or
    backend == "netbsd" or backend == "openbsd" or backend == "dragonfly"
if (standalone or has_config("os_only")) and not use_wasi_runtime then
    if XOS_COMPONENTS and not XOS_COMPONENTS.common then
        target("os")
            set_kind("phony")
            on_load(function ()
                raise("OS requires Common on this platform. Enable common in xmake.config.lua.")
            end)
        target_end()
        return
    end
    includes("../../common/xmake.lua")
end

rule("nxr.os.sdk")
    before_build(function (target)
        -- Top-level sources may write their dependency files before any backend directory exists.
        os.mkdir(target:dependir())
    end)
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("libraries") == false then
            return
        end

        local common = target:dep("common")
        local libdir = target:libdir()
        local common_library = ""
        if common then
            common_library = path.filename(common:targetfile())
            os.vcp(common:targetfile(), path.join(libdir, common_library))
        end
        if option.get("headers") == false then
            return
        end

        local function link_interface(key)
            local values = table.wrap(target:get(key, {interface = true}))
            if common then
                values = table.join(values, table.wrap(common:get(key, {interface = true})))
            end
            return table.concat(table.unique(values), ";")
        end

        local cmakedir = path.join(libdir, "cmake", "NXROs")
        local fields = {
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            OS_LIBRARY = path.filename(target:targetfile()),
            COMMON_LIBRARY = common_library,
            SYSTEM_LIBRARIES = link_interface("syslinks"),
            FRAMEWORKS = link_interface("frameworks"),
            DESKTOP_PORTAL = table.contains(table.wrap(target:get("defines")),
                "NXR_OS_HAS_DESKTOP_PORTAL") and "TRUE" or "FALSE",
            WASI_NO_EXCEPTIONS = common and "FALSE" or "TRUE"
        }
        local source = path.join(target:scriptdir(), "cmake", "NXROsConfig.cmake.in")
        os.mkdir(cmakedir)
        local content = io.readfile(source):gsub("@([A-Z_]+)@", fields)
        io.writefile(path.join(cmakedir, "NXROsConfig.cmake"), content)
    end)
    after_uninstall(function (target)
        if target:installdir() then
            os.tryrm(path.join(target:libdir(), "cmake", "NXROs", "NXROsConfig.cmake"))
        end
    end)
rule_end()

rule("nxr.os.desktop-portal")
    on_load(function (target)
        if target:is_cross() and not os.getenv("PKG_CONFIG_SYSROOT_DIR") then
            return
        end
        local find_package = import("lib.detect.find_package")
        local gio = find_package("pkgconfig::gio-2.0", {system = true, external = true})
        if gio then
            target:add("defines", "NXR_OS_HAS_DESKTOP_PORTAL")
            target:add("sysincludedirs", gio.sysincludedirs or gio.includedirs or {})
            target:add("linkdirs", gio.linkdirs or {}, {public = true})
            target:add("links", gio.links or {}, {public = true})
        end
    end)
rule_end()

target("os")
    add_files("system-support.cc")
    add_headerfiles("../../common/types/(system-support.h)", {prefixdir = "common/types"})
    add_rules("nxr.os.sdk")
    set_kind("static")
    set_languages("cxx20")
    if backend == "wasi" or backend == "emscripten" then
        on_load(function (target)
            assert(target:is_plat("wasm", "cross"),
                "The WebAssembly backend requires a WebAssembly target (-p wasm or -p cross).")
        end)
    end
    if use_wasi_runtime then
        add_files("../../common/path/*.cc", "../../common/strings/utf8.cc")
        add_includedirs("../..", {public = true})
        add_cxxflags("-fno-exceptions", {public = true})
    else
        add_deps("common")
    end
    add_includedirs("..", {public = true})
    add_headerfiles("(*.h)", {prefixdir = "os"})
    add_headerfiles("../../common/(types/result.h)", "../../common/(path/path.h)",
        {prefixdir = "common"})
    add_files("system-preferences.cc")
    add_files("process-inspection.cc", "backend/port-inspection.cc")
    if uikit or backend == "watchos" or android or backend == "harmonyos" then
        add_defines("NXR_OS_HAS_LOCAL_PORT_OWNERS")
    end
    if backend == "windows" or backend == "macos" then
        add_files("backend/" .. backend .. "/process-inspection.cc",
            "backend/" .. backend .. "/port-inspection.cc")
        add_defines("NXR_OS_HAS_PROCESS_INVENTORY", "NXR_OS_HAS_PORT_OWNERS")
    elseif backend == "linux" or android or backend == "harmonyos" then
        add_files("backend/linux/process-inspection.cc", "backend/linux/port-inspection.cc",
            "backend/linux/socket-diagnostics.cc")
        add_defines("NXR_OS_HAS_PROCESS_INVENTORY", "NXR_OS_HAS_PORT_OWNERS")
    elseif backend == "bsd" or backend == "freebsd" or backend == "netbsd" then
        add_files("backend/bsd/process-inspection.cc")
        add_defines("NXR_OS_HAS_BSD_PROCESS_BACKEND")
    end
    if apple then
        add_files("backend/apple/system-preferences.mm")
        add_mxflags("-fobjc-arc")
        add_frameworks("CoreFoundation", "Foundation", {public = true})
        if uikit then
            add_defines("NXR_OS_HAS_UIKIT_THEME")
            add_frameworks("UIKit", {public = true})
        end
    elseif backend == "windows" then
        add_files("backend/windows/system-preferences.cc", "backend/windows/current-user.cc")
        add_syslinks("advapi32", "userenv", {public = true})
    else
        add_files("backend/system-preferences.cc")
        if android then
            add_files("backend/android/system-preferences.cc")
        end
        if desktop_portal then
            add_files("backend/desktop-portal.cc")
            add_rules("nxr.os.desktop-portal")
        end
    end
    if backend ~= "windows" then
        add_files("backend/current-user.cc")
    end
    if uikit then
        add_files("backend/apple/preference-monitor.mm")
    elseif backend == "watchos" then
        add_files("backend/watchos/preference-monitor.mm")
    elseif backend ~= "wasi" and backend ~= "emscripten" and backend ~= "generic" then
        add_files("backend/poll-system-preferences.cc")
    end
    if backend == "harmonyos" then
        add_syslinks("dl", {public = true})
    end
    add_files("backend/detail/capability.cc", "backend/detail/configuration.cc",
        "backend/detail/descriptor-options.cc", "backend/detail/directory-descriptor.cc",
        "backend/detail/directory-scan.cc",
        "backend/detail/environment.cc", "backend/detail/filesystem.cc",
        "backend/detail/identity.cc", "backend/detail/metadata.cc", "backend/detail/process.cc",
        "backend/detail/system.cc")
    if backend == "windows" then
        add_cxxflags("/utf-8", {tools = "cl"})
        add_defines("NXR_OS_HAS_WINDOWS_CRT")
        add_files("backend/windows/descriptor.cc")
    else
        add_files("backend/detail/descriptor.cc")
    end
    if backend == "bsd" then
        add_files("backend/freebsd/backend.cc", "backend/netbsd/backend.cc",
            "backend/openbsd/backend.cc", "backend/dragonfly/backend.cc")
        add_files("backend/bsd/backend.cc")
    else
        add_files("backend/" .. backend .. "/backend.cc")
    end
    if backend == "windows" then
        add_defines("NXR_OS_HAS_NATIVE", "NOMINMAX")
        add_files("backend/windows/environment.cc")
        add_syslinks("bcrypt", "iphlpapi", "ws2_32", {public = true})
    elseif backend == "wasi" or backend == "emscripten" then
        add_defines("NXR_OS_HAS_LIBC_ENVIRONMENT", "NXR_OS_HAS_LIBC_DIRECTORY_SCAN")
        add_files("backend/detail/posix-environment.cc")
    elseif backend == "generic" then
        add_files("backend/generic/environment.cc")
    else
        add_defines("NXR_OS_HAS_NATIVE", "NXR_OS_HAS_POSIX")
        if backend == "freebsd" or backend == "netbsd" or backend == "openbsd" or backend == "dragonfly" then
            add_defines("NXR_OS_EXPLICIT_BACKEND")
        end
        add_files("backend/detail/posix-environment.cc")
    end
    if backend == "linux" or backend == "macos" or backend == "bsd" or backend == "freebsd" or
       backend == "netbsd" or backend == "openbsd" or backend == "dragonfly" or backend == "aix" or
       backend == "haiku" or backend == "solaris" or backend == "cygwin" then
        add_defines("NXR_OS_HAS_POSIX_PROCESS")
    end
    if backend == "linux" or backend == "bsd" or backend == "freebsd" or backend == "netbsd" or
       backend == "openbsd" or backend == "dragonfly" or backend == "aix" or backend == "solaris" then
        add_syslinks("pthread", {public = true})
    end
    if backend == "solaris" then
        add_syslinks("socket", "nsl", {public = true})
    end
    if backend == "linux" then
        -- Keep native stat, directory iteration and positioned I/O on the same large-file ABI.
        add_defines("_FILE_OFFSET_BITS=64")
    end
    if is_plat("android") then
        set_runtimes("c++_shared")
    end
    if android or backend == "harmonyos" then
        -- Applications link the static SDK into JNI and N-API shared libraries.
        add_cxflags("-fPIC")
    end
target_end()

if os.projectdir() == os.scriptdir() then
    includes("../../benchmark/os/xmake.lua")
end
