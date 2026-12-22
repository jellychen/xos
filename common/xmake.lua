if not xos_common_platform then
    includes("platform.lua")
end
local platform = xos_common_platform(get_config("plat") or os.host(), get_config("target_os"),
    get_config("toolchain"))
XOS_COMMON_PLATFORM = platform
if not platform.portable then
    includes("abseil-package.lua")
end

local tbb_root = get_config("tbb_root") or ""
-- A supplied SDK path selects the installation for enabled modules. Common remains optional
-- so it does not pull oneTBB into a serial Nerion build through its dependency on Common.
local common_onetbb = has_config("common_onetbb") or has_config("ui_onetbb")

if common_onetbb and not platform.portable and tbb_root == "" then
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
            PORTABLE = table.contains(table.wrap(target:get("defines")),
                "COMMON_PORTABLE") and "TRUE" or "FALSE",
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

if platform.portable then
    includes("portable.lua")
    return
end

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
    add_headerfiles("(container/*.h)", "(crc/*.h)", "(synchronization/barrier.h)",
        "(synchronization/blocking_counter.h)", "(synchronization/mutex.h)",
        "(synchronization/notification.h)", {prefixdir = "common"})
    add_headerfiles("(random/generator.h)", "(random/random.h)", "(random/state.h)",
        "(random/system-random.h)", {prefixdir = "common"})
    add_headerfiles("(files/filecmp/*.h)", {prefixdir = "common"})
    add_headerfiles("(files/tempfile/*.h)", {prefixdir = "common"})
    add_headerfiles("(process/subprocess*.h)", "(process/completed-process.h)", {prefixdir = "common"})
    add_headerfiles("(files/shutil/shutil.h)", "(files/shutil/archive.h)",
        "(files/shutil/disk-usage.h)", "(files/shutil/tree-options.h)", {prefixdir = "common"})
    add_headerfiles("(time/timer-scheduler.h)", "(timer/timer.h)", "(timer/timer-handle.h)", "(timer/timer-callback.h)",
        {prefixdir = "common"})
    add_headerfiles("(threading/parallel.h)", "(threading/parallel-options.h)",
        {prefixdir = "common"})
    add_files("diagnostics/*.cc", "files/*.cc", "files/shutil/*.cc", "files/tempfile/*.cc",
        "files/filecmp/*.cc", "functional/*.cc", "json/*.cc", "memory/*.cc", "metrics/*.cc",
        "numerics/*.cc", "path/*.cc", "process/*.cc", "random/*.cc", "strings/*.cc", "thread/*.cc",
        "thread/backend/task-event-looper.cc", "threading/*.cc", "time/*.cc", "timer/*.cc", "types/*.cc", "uuid/*.cc")
    if platform.windows then
        add_files("process/backend/windows/*.cc")
    elseif platform.launch then
        add_files("process/backend/posix/process.cc", "process/backend/posix/pipe.cc",
            "process/backend/posix/fork-exec.cc")
        if platform.system == "macos" then
            add_files("process/backend/macos/*.cc")
        else
            add_files("process/backend/posix/environment.cc")
        end
        if platform.system == "android" then
            add_files("process/backend/android/*.cc")
        else
            add_files("process/backend/posix/spawn.cc")
        end
        if platform.epoll or platform.system == "harmony" then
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
            if platform.windows and (os.isfile(path.join(tbb_libdir, "tbb12.lib")) or
                os.isfile(path.join(tbb_libdir, "libtbb12.dll.a"))) then
                tbb_lib = "tbb12"
            end
            add_sysincludedirs(path.join(tbb_root, "include"))
            add_linkdirs(tbb_libdir, {public = true})
            add_links(tbb_lib, {public = true})
            if platform.windows then
                add_defines("__TBB_NO_IMPLICIT_LINKAGE")
            else
                add_rpathdirs(tbb_libdir, {public = true})
            end
        else
            add_packages("tbb", {public = true})
        end
    end
    if platform.apple then
        add_headerfiles("(thread/backend/apple/run-loop.h)", {prefixdir = "common"})
        add_files("thread/backend/apple/*.mm")
        add_files("thread/backend/" .. platform.system .. "/*.mm")
        add_frameworks("CoreFoundation", {public = true})
        if platform.system == "macos" then
            add_frameworks("Foundation", {public = true})
        end
    end
    if platform.posix then
        add_headerfiles("(thread/backend/posix/io-run-loop.h)", {prefixdir = "common"})
        add_files("thread/backend/posix/*.cc")
        add_defines("COMMON_HAS_POSIX_IO_RUN_LOOP", {public = true})
    end
    if platform.epoll then
        add_files("thread/backend/linux/*.cc")
    end
    if platform.windows then
        add_cxxflags("/utf-8", {tools = "cl"})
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
    elseif platform.pthread then
        add_syslinks("pthread", {public = true})
    elseif platform.system == "android" then
        if is_plat("android") then
            set_runtimes("c++_shared")
        end
        add_files("thread/backend/android/*.cc")
        add_syslinks("android", "dl", {public = true})
    elseif platform.system == "harmony" then
        add_headerfiles("(thread/backend/harmony/event-looper.h)", {prefixdir = "common"})
        add_files("thread/backend/harmony/*.cc")
        add_syslinks("ace_napi.z", {public = true})
    end
    if platform.system == "solaris" then
        add_syslinks("rt", "socket", {public = true})
    end
    if platform.system == "android" or platform.system == "harmony" then
        add_cxflags("-fPIC")
    end
target_end()
