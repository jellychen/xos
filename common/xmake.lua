includes("abseil-package.lua")

local common_apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros")
local apple_event_looper_backend = {
    macosx = "macos", iphoneos = "ios", watchos = "watchos",
    appletvos = "tvos", applexros = "visionos"
}
local common_posix_io = common_apple or is_plat("linux", "bsd", "android", "harmony")
local common_windows = is_plat("windows", "mingw")
local process_cross_os = is_plat("cross") and get_config("target_os") or nil
local function process_targets(...)
    return is_plat(...) or table.contains({...}, process_cross_os)
end
local tbb_root = get_config("tbb_root") or ""
-- A supplied SDK path selects the installation for enabled modules. Common remains optional
-- so it does not pull oneTBB into a serial Nerion build through its dependency on Common.
local common_onetbb = has_config("common_onetbb") or has_config("ui_onetbb")

if common_onetbb and tbb_root == "" then
    add_requires("tbb 2022.1.0")
end

rule("xos.common.sdk")
    after_install(function (target)
        import("core.base.option")
        if not target:installdir() or option.get("headers") == false or
            option.get("libraries") == false then
            return
        end

        local cmakedir = path.join(target:libdir(), "cmake", "XOSCommon")
        local function interface(key)
            return table.concat(table.wrap(target:get(key, {interface = true})), ";")
        end
        local fields = {
            INCLUDE_DIR = path.unix(path.relative(target:includedir(), cmakedir)),
            ARCHIVE = path.filename(target:targetfile()),
            SYSTEM_LIBRARIES = interface("syslinks"),
            FRAMEWORKS = interface("frameworks"),
            DEFINES = interface("defines"),
            ONETBB = table.contains(table.wrap(target:get("defines")),
                "COMMON_HAS_ONETBB") and "TRUE" or "FALSE"
        }
        local template = path.join(target:scriptdir(), "cmake", "XOSCommonConfig.cmake.in")
        local content = io.readfile(template):gsub("@([A-Z_]+)@", fields)
        os.mkdir(cmakedir)
        io.writefile(path.join(cmakedir, "XOSCommonConfig.cmake"), content)
    end)
    after_uninstall(function (target)
        if target:installdir() then
            os.tryrm(path.join(target:libdir(), "cmake", "XOSCommon", "XOSCommonConfig.cmake"))
        end
    end)
rule_end()

target("common")
    set_kind("static")
    set_languages("cxx20")
    add_rules("xos.common.sdk")
    add_includedirs("..", {public = true})
    add_packages("xos_abseil", {public = true})
    add_headerfiles("(diagnostics/check.h)", "(diagnostics/log.h)", "(diagnostics/log-level.h)",
        "(diagnostics/source-location.h)", "(diagnostics/stack-trace.h)", "(diagnostics/trace-event.h)",
        "(diagnostics/trace-recorder.h)", "(diagnostics/trace-scope.h)", {prefixdir = "common"})
    add_headerfiles("(feature/*.h)", "(files/util.h)", "(files/file.h)",
        "(files/file-info.h)", "(files/file-transfer.h)", "(files/mapped-file.h)",
        "(files/enumerator.h)", "(files/enumeration-options.h)", "(files/entry.h)",
        "(files/temporary-directory.h)", "(functional/*.h)", "(json/codec.h)", "(memory/*.h)",
        "(metrics/*.h)", "(numerics/*.h)", "(observer/*.h)", "(path/path.h)", "(process/command-line.h)", "(process/process.h)", "(strings/*.h)",
        "(thread/bind-post-task.h)", "(thread/event-looper.h)", "(thread/post-task-and-reply.h)", "(thread/run-loop.h)",
        "(thread/scoped-blocking-call.h)", "(thread/sequence-token.h)", "(thread/sequenced-task-runner.h)",
        "(thread/stop-*.h)",
        "(thread/task-environment.h)", "(thread/task-queue.h)", "(thread/task-runner-options.h)",
        "(thread/task-thread.h)",
        "(thread/task-runner.h)", "(thread/task-ticket.h)", "(thread/task-traits.h)",
        "(thread/waitable-event-watcher.h)", "(thread/waitable-event.h)",
        "(time/clock.h)", "(time/date*.h)", "(time/deadline.h)",
        "(time/*-timer.h)", "(types/*.h)",
        {prefixdir = "common"})
    add_headerfiles("(uuid/uuid.h)", "(uuid/fields.h)", {prefixdir = "common"})
    add_headerfiles("(json/nlohmann/json.hpp)", {prefixdir = "common"})
    add_installfiles("json/nlohmann/(LICENSE.MIT)",
        {prefixdir = "share/common/licenses/nlohmann-json"})
    add_headerfiles("(format/format.h)", "(format/fmt/*.h)", {prefixdir = "common"})
    add_installfiles("format/fmt/(LICENSE)", {prefixdir = "share/common/licenses/fmt"})
    add_headerfiles("(container/*.h)", "(crc/*.h)", "(synchronization/*.h)",
        {prefixdir = "common"})
    add_headerfiles("(random/generator.h)", "(random/random.h)", "(random/state.h)",
        "(random/system-random.h)", {prefixdir = "common"})
    add_headerfiles("(files/filecmp/*.h)", {prefixdir = "common"})
    add_headerfiles("(files/tempfile/*.h)", {prefixdir = "common"})
    add_headerfiles("(process/subprocess*.h)", "(process/completed-process.h)", {prefixdir = "common"})
    add_headerfiles("(files/shutil/shutil.h)", "(files/shutil/archive.h)",
        "(files/shutil/disk-usage.h)", "(files/shutil/tree-options.h)", {prefixdir = "common"})
    add_headerfiles("(time/timer-scheduler.h)", "(timer/timer.h)", "(timer/timer-handle.h)",
        {prefixdir = "common"})
    add_headerfiles("(threading/parallel.h)", "(threading/parallel-options.h)",
        {prefixdir = "common"})
    add_files("diagnostics/*.cc", "files/*.cc", "files/shutil/*.cc", "files/tempfile/*.cc",
        "files/filecmp/*.cc", "functional/*.cc", "json/*.cc", "memory/*.cc", "metrics/*.cc",
        "numerics/*.cc", "path/*.cc", "process/*.cc", "random/*.cc", "strings/*.cc", "thread/*.cc",
        "thread/backend/task-event-looper.cc", "threading/*.cc", "time/*.cc", "timer/*.cc", "types/*.cc", "uuid/*.cc")
    if process_targets("windows", "mingw") then
        add_files("process/backend/windows/*.cc")
    elseif process_targets("macosx", "macos", "linux", "bsd", "freebsd", "netbsd",
            "openbsd", "dragonfly", "android", "harmony", "harmonyos", "ohos") then
        add_files("process/backend/posix/process.cc", "process/backend/posix/pipe.cc",
            "process/backend/posix/fork-exec.cc")
        if process_targets("macosx", "macos") then
            add_files("process/backend/macos/*.cc")
        else
            add_files("process/backend/posix/environment.cc")
        end
        if process_targets("android") then
            add_files("process/backend/android/*.cc")
        else
            add_files("process/backend/posix/spawn.cc")
        end
        if process_targets("linux", "android", "harmony", "harmonyos", "ohos") then
            add_files("process/backend/linux/*.cc")
        else
            add_files("process/backend/posix/readiness.cc")
        end
    else
        add_files("process/backend/unsupported/*.cc")
    end
    add_files("format/fmt/format.cc", "format/fmt/os.cc",
        {includedirs = path.join(os.scriptdir(), "format")})
    if common_onetbb then
        add_defines("COMMON_HAS_ONETBB")
        if tbb_root ~= "" then
            local tbb_libdir = path.join(tbb_root, "lib")
            local tbb_lib = "tbb"
            if common_windows and (os.isfile(path.join(tbb_libdir, "tbb12.lib")) or
                os.isfile(path.join(tbb_libdir, "libtbb12.dll.a"))) then
                tbb_lib = "tbb12"
            end
            add_sysincludedirs(path.join(tbb_root, "include"))
            add_linkdirs(tbb_libdir, {public = true})
            add_links(tbb_lib, {public = true})
            if common_windows then
                add_defines("__TBB_NO_IMPLICIT_LINKAGE")
            else
                add_rpathdirs(tbb_libdir, {public = true})
            end
        else
            add_packages("tbb", {public = true})
        end
    end
    if common_apple then
        add_headerfiles("(thread/backend/apple/run-loop.h)", {prefixdir = "common"})
        add_files("thread/backend/apple/*.mm")
        local backend = apple_event_looper_backend[get_config("plat") or os.host()]
        add_files("thread/backend/" .. backend .. "/*.mm")
        add_frameworks("CoreFoundation", {public = true})
        if is_plat("macosx") then
            add_frameworks("Foundation", {public = true})
        end
    end
    if common_posix_io then
        add_headerfiles("(thread/backend/posix/io-run-loop.h)", {prefixdir = "common"})
        add_files("thread/backend/posix/*.cc")
        add_defines("COMMON_HAS_POSIX_IO_RUN_LOOP", {public = true})
    end
    if is_plat("linux", "android") then
        add_files("thread/backend/linux/*.cc")
    end
    if common_windows then
        add_headerfiles("(thread/backend/windows/run-loop.h)", "(thread/backend/windows/io-run-loop.h)",
            "(thread/backend/windows/job-notification.h)",
            {prefixdir = "common"})
        add_files("thread/backend/windows/*.cc")
        add_syslinks("user32", "bcrypt", "shlwapi", "advapi32", "dbghelp", {public = true})
        if is_plat("mingw") then
            -- MinGW's Abseil thread identity uses POSIX thread-local storage.
            -- Propagate the import library through static consumers to the final executable.
            add_syslinks("pthread", {public = true})
        end
        add_defines("COMMON_HAS_WINDOWS_RUN_LOOP", {public = true})
        add_defines("COMMON_HAS_WINDOWS_IO_RUN_LOOP", {public = true})
        add_defines("NOMINMAX")
    elseif is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    elseif is_plat("android") then
        set_runtimes("c++_shared")
        add_files("thread/backend/android/*.cc")
        add_syslinks("android", "dl", {public = true})
    elseif is_plat("harmony") then
        add_headerfiles("(thread/backend/harmony/event-looper.h)", {prefixdir = "common"})
        add_files("thread/backend/harmony/*.cc")
        add_syslinks("ace_napi.z", {public = true})
    end
    if is_plat("android", "harmony") then
        add_cxflags("-fPIC")
    end
target_end()
