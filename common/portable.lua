-- Hosted C++20 subset for WebAssembly and targets with no known native ABI.
-- No task workers, native dispatcher, process launcher or host Abseil installation.
target("common")
    set_kind("static")
    set_languages("cxx20")
    add_rules("xos.common.sdk")
    add_includedirs("..", {public = true})
    xos_common_portable_runtime(XOS_COMMON_PLATFORM.system)
    add_headerfiles("(types/result.h)", "(types/system-support.h)", "(functional/scope-exit.h)",
        "(files/file.h)", "(files/file-info.h)", "(files/file-transfer.h)", "(files/util.h)",
        "(numerics/checked-math.h)", "(numerics/secure-random.h)", "(path/path.h)",
        "(process/command-line.h)", "(process/process.h)", "(strings/ascii.h)", "(strings/search.h)",
        "(strings/utf8.h)", "(thread/scoped-blocking-call.h)", "(time/clock.h)", "(time/date*.h)",
        "(time/deadline.h)", "(timer/timer.h)", "(timer/timer-handle.h)", "(timer/timer-callback.h)", "(uuid/uuid.h)",
        "(uuid/fields.h)", {prefixdir = "common"})
    add_files("files/file-path-validation.cc", "files/file.cc", "files/util.cc",
        "numerics/secure-random.cc", "path/*.cc", "process/command-line.cc", "process/process.cc",
        "process/backend/unsupported/*.cc", "strings/ascii.cc", "strings/utf8.cc",
        "thread/scoped-blocking-call.cc", "time/calendar.cc", "time/date.cc", "time/iso-parser.cc",
        "time/local-date.cc", "timer/*.cc", "uuid/*.cc")
    if XOS_COMMON_PLATFORM.system == "emscripten" then
        -- Emscripten supplies POSIX file operations over its virtual filesystem.
        add_files("files/file-posix.cc", "files/atomic-write.cc", "files/temporary-path.cc",
            "files/temporary-directory.cc", "files/tempfile/*.cc")
        add_headerfiles("(files/temporary-directory.h)", "(files/tempfile/*.h)", {prefixdir = "common"})
    else
        add_files("files/file-unsupported.cc")
    end
    if XOS_COMMON_PLATFORM.system ~= "wasi" then
        -- These APIs report invalid input with C++ exceptions.
        add_headerfiles("(json/codec.h)", "(json/nlohmann/json.hpp)", "(types/value.h)",
            "(strings/base64.h)", "(strings/split.h)", "(strings/transform.h)", {prefixdir = "common"})
        add_installfiles("json/nlohmann/(LICENSE.MIT)",
            {prefixdir = "share/common/licenses/nlohmann-json"})
        add_files("json/*.cc", "types/value.cc", "strings/base64.cc", "strings/split.cc",
            "strings/transform.cc")
    end
target_end()
