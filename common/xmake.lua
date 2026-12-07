local common_apple = is_plat("macosx", "iphoneos", "watchos", "appletvos", "applexros")
local common_posix_io = common_apple or is_plat("linux", "bsd", "android")
local common_windows = is_plat("windows", "mingw")
local tbb_root = get_config("tbb_root") or ""
local common_onetbb = tbb_root ~= "" or has_config("common_onetbb")

if common_onetbb and tbb_root == "" then
    add_requires("tbb 2022.1.0")
end

target("common")
    set_kind("static")
    set_languages("cxx20")
    add_includedirs("..", {public = true})
    add_headerfiles("(diagnostics/check.h)", "(diagnostics/log.h)", "(diagnostics/log-level.h)",
        "(diagnostics/source-location.h)", "(diagnostics/stack-trace.h)", "(diagnostics/trace-event.h)",
        "(diagnostics/trace-recorder.h)", "(diagnostics/trace-scope.h)", {prefixdir = "common"})
    add_headerfiles("(feature/*.h)", "(files/util.h)", "(files/file.h)",
        "(files/file-info.h)", "(files/file-transfer.h)", "(files/mapped-file.h)",
        "(files/enumerator.h)", "(files/enumeration-options.h)", "(files/entry.h)",
        "(files/temporary-directory.h)", "(functional/*.h)", "(json/codec.h)", "(memory/*.h)",
        "(metrics/*.h)", "(numerics/*.h)", "(observer/*.h)", "(path/path.h)", "(process/command-line.h)", "(process/process.h)", "(strings/*.h)",
        "(thread/bind-post-task.h)", "(thread/post-task-and-reply.h)", "(thread/run-loop.h)",
        "(thread/scoped-blocking-call.h)", "(thread/sequence-token.h)", "(thread/sequenced-task-runner.h)",
        "(thread/task-environment.h)", "(thread/task-queue.h)", "(thread/task-runner-options.h)",
        "(thread/task-runner.h)", "(thread/task-ticket.h)", "(thread/task-traits.h)",
        "(thread/waitable-event-watcher.h)", "(thread/waitable-event.h)",
        "(time/clock.h)", "(time/date*.h)", "(time/deadline.h)",
        "(time/*-timer.h)", "(types/*.h)",
        {prefixdir = "common"})
    add_headerfiles("(uuid/uuid.h)", "(uuid/fields.h)", {prefixdir = "common"})
    add_headerfiles("(json/nlohmann/json.hpp)", {prefixdir = "common"})
    add_installfiles("json/nlohmann/(LICENSE.MIT)",
        {prefixdir = "share/common/licenses/nlohmann-json"})
    add_headerfiles("(random/generator.h)", "(random/random.h)", "(random/state.h)",
        "(random/system-random.h)", {prefixdir = "common"})
    add_headerfiles("(files/filecmp/*.h)", {prefixdir = "common"})
    add_headerfiles("(files/tempfile/*.h)", {prefixdir = "common"})
    add_headerfiles("(files/shutil/shutil.h)", "(files/shutil/archive.h)",
        "(files/shutil/disk-usage.h)", "(files/shutil/tree-options.h)", {prefixdir = "common"})
    add_headerfiles("(time/timer-scheduler.h)", {prefixdir = "common"})
    add_headerfiles("(threading/parallel.h)", "(threading/parallel-options.h)",
        {prefixdir = "common"})
    add_files("diagnostics/*.cc", "files/*.cc", "files/shutil/*.cc", "files/tempfile/*.cc",
        "files/filecmp/*.cc", "functional/*.cc", "json/*.cc", "memory/*.cc", "metrics/*.cc",
        "numerics/*.cc", "path/*.cc", "process/*.cc", "random/*.cc", "strings/*.cc", "thread/*.cc",
        "threading/*.cc", "time/*.cc", "types/*.cc", "uuid/*.cc")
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
        add_headerfiles("(thread/apple/run-loop.h)", {prefixdir = "common"})
        add_files("thread/apple/run-loop.mm")
        add_frameworks("CoreFoundation", {public = true})
    end
    if common_posix_io then
        add_headerfiles("(thread/posix/io-run-loop.h)", {prefixdir = "common"})
        add_files("thread/posix/io-run-loop.cc", "thread/posix/io-poller*.cc")
        add_defines("COMMON_HAS_POSIX_IO_RUN_LOOP", {public = true})
    end
    if common_windows then
        add_headerfiles("(thread/windows/run-loop.h)", "(thread/windows/io-run-loop.h)",
            "(thread/windows/job-notification.h)",
            {prefixdir = "common"})
        add_files("thread/windows/run-loop.cc", "thread/windows/io-run-loop.cc",
            "thread/windows/job-notification.cc")
        add_syslinks("user32", "bcrypt", "shlwapi", {public = true})
        add_defines("COMMON_HAS_WINDOWS_RUN_LOOP", {public = true})
        add_defines("COMMON_HAS_WINDOWS_IO_RUN_LOOP", {public = true})
        add_defines("NOMINMAX")
    elseif is_plat("linux", "bsd") then
        add_syslinks("pthread", {public = true})
    elseif is_plat("android") then
        set_runtimes("c++_shared")
        add_syslinks("dl", {public = true})
    end
    if is_plat("android", "harmony") then
        add_cxflags("-fPIC")
    end
target_end()
