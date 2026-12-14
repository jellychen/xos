/**
 * @file portable.cc
 * @brief Records C++ termination on targets without a native Crashpad port.
 */

#include "crash-catcher.h"

#include <cstdio>
#include <cstdlib>
#include <exception>

namespace XOS::CrashCatcher {

namespace {

/**
 * @brief Append-only stream retained until process exit to avoid allocating paths at termination.
 */
std::FILE* report = nullptr;

/**
 * @brief Preserves the host's previous termination policy.
 */
std::terminate_handler previous = nullptr;

/**
 * @brief Writes a best-effort marker before delegating to the original handler.
 */
[[noreturn]] void RecordTermination() noexcept {
    std::fputs("std::terminate\n", report);
    std::fflush(report);
    if (previous) {
        previous();
    }
    std::abort();
}

}

/**
 * @brief Identifies the portable termination backend.
 * @return Always false because termination records contain no native dump.
 */
bool HasCrashpad() noexcept {
    return false;
}

/**
 * @brief Opens the termination log before changing process-wide policy.
 * @param directory Borrowed writable log directory.
 * @param handler Must be empty because no external helper can run.
 * @return True when the termination hook is installed.
 * @throws std::bad_alloc If path allocation fails.
 */
bool Start(const std::filesystem::path& directory, const std::filesystem::path& handler) {
    if (report) {
        return true;
    }
    if (directory.empty() || !handler.empty()) {
        return false;
    }

    /*
     * A failed open must leave the host's termination handler intact for a later retry.
     */
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) {
        return false;
    }

    /*
     * Use native path encoding so non-ASCII directories work on Windows too.
     */
    const auto file = directory / "terminate.log";
#ifdef _WIN32
    report = _wfopen(file.c_str(), L"ab");
#else
    report = std::fopen(file.c_str(), "ab");
#endif
    if (!report) {
        return false;
    }
    previous = std::set_terminate(RecordTermination);
    return true;
}

}
