/**
 * @file me-tests.cc
 * @brief Exercises process queries and reversible settings in a dedicated test process.
 */

#include "components/me/me.h"

#include <cerrno>
#include <cstdio>

#if !defined(__wasi__)
#include <csignal>
#endif

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <sys/stat.h>
#include <windows.h>
#elif !defined(__wasi__) && !defined(__EMSCRIPTEN__) && !defined(XOS_ME_TEST_GENERIC)
#include <unistd.h>
#endif

namespace {

using namespace XOS::Me;
using namespace std::chrono_literals;
using namespace std::string_view_literals;

/**
 * @brief Checks deterministic CPU arithmetic without relying on scheduler timing.
 * @return True if valid intervals and invalid observations are distinguished.
 */
[[nodiscard]] bool CheckSamples() noexcept {
    /*
     * Simulate two busy cores, an idle interval and a fork with a new PID.
     */
    CpuSample before{{}, 1s, 42};
    CpuSample after{before.timestamp_ + 250ms, 1500ms, 42};
    if (GetCpuUsage(before, after) != 200.0 || GetCpuUsage(before, before) ||
        GetCpuUsage(after, before)) {
        return false;
    }
    after.cpu_time_ = 0ns;
    if (GetCpuUsage(before, after)) {
        return false;
    }
    after.cpu_time_ = before.cpu_time_;
    if (GetCpuUsage(before, after) != 0.0) {
        return false;
    }
    after.process_id_ = 43;
    return !GetCpuUsage(before, after);
}

/**
 * @brief Compares live observations to native process identity and resource invariants.
 * @return True if supported readings are consistent.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool CheckQueries() {
    /*
     * Read every public field group even on runtimes without native process IDs.
     */
    const auto pid          = GetProcessId();
    const auto usage        = GetResourceUsage();
    const auto affinity     = GetCpuAffinity();
    const auto count        = GetAvailableCpuCount();
    const auto sample       = GetCpuSample();
    const auto restrictions = GetRestrictions();
    const auto arguments    = GetArguments();
    if ((affinity && (affinity->empty() || count != affinity->size())) ||
        (sample && sample->process_id_ != pid) ||
        (restrictions.cpu_quota_ && *restrictions.cpu_quota_ <= 0.0) ||
        (usage.thread_count_ && !*usage.thread_count_) || GetCpuUsage()) {
        return false;
    }

    /*
     * The test runner supplies a quoted argument and a distinct trailing argument.
     */
    if (arguments &&
        (arguments->size() != 3 || (*arguments)[1] != "two words" || (*arguments)[2] != "last")) {
        return false;
    }
#if defined(XOS_ME_TEST_GENERIC) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    return !pid && !GetParentProcessId() && !GetPriority() && !GetMemoryUsage();
#else
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (pid != GetCurrentProcessId()) {
        return false;
    }
#else
    if (pid != static_cast<std::uint64_t>(getpid()) ||
        GetParentProcessId() != static_cast<std::uint64_t>(getppid())) {
        return false;
    }
#endif
#if defined(__APPLE__) || defined(__linux__) || (defined(_WIN32) && !defined(__CYGWIN__))
    /*
     * Major native hosts supply identity, live memory and process CPU accounting.
     */
    if (!arguments || !GetStartTime() || !GetUptime() || !GetExecutablePath() ||
        !usage.resident_memory_bytes_.value_or(0) || !GetMemoryUsage().value_or(0) ||
        !usage.thread_count_ || !usage.descriptor_count_ || !usage.page_faults_ || !sample ||
        !GetCpuUsage() || !GetCpuTime() || !GetPriority()) {
        return false;
    }
#endif
    return pid && GetParentProcessId() && GetUserId() && GetGroupId() && GetProcessName();
#endif
}

/**
 * @brief Exercises process-global changes and restores the previous state.
 * @return True if changes round-trip and invalid input is rejected.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
[[nodiscard]] bool CheckSettings() {
    /*
     * Reject invalid inputs without mutating the directory or truncating names.
     */
    const auto directory = GetWorkingDirectory();
    const auto name      = GetProcessName();
    if (SetWorkingDirectory(".\0rest"sv) || SetWorkingDirectory("") ||
        SetProcessName("bad\0name"sv) || SetProcessName("") || SetCpuAffinity({}) ||
        SetFileCreationMask(01000) || GetWorkingDirectory() != directory ||
        GetProcessName() != name) {
        return false;
    }
#if defined(XOS_ME_TEST_GENERIC) || defined(__wasi__) || defined(__EMSCRIPTEN__)
    /*
     * Unsupported operations must not appear to succeed or report a zero limit.
     */
    if (SetPriority(0) || GetResourceLimit(Resource::OPEN_FILES) ||
        SetSoftResourceLimit(Resource::OPEN_FILES, 128) || SetProcessName("test") ||
        SetFileCreationMask(0)) {
        return false;
    }
#else
    /*
     * Return to the absolute saved directory before changing other settings.
     */
    if (!directory || !SetWorkingDirectory("..") || !GetWorkingDirectory() ||
        !SetWorkingDirectory(*directory) || GetWorkingDirectory() != directory) {
        return false;
    }

    /*
     * Reapplying the observed mask must not discard eligible CPUs.
     */
    if (const auto mask = GetCpuAffinity()) {
        if (!SetCpuAffinity(*mask) || GetCpuAffinity() != mask) {
            return false;
        }
    }
#if defined(__APPLE__) || defined(__linux__)
    /*
     * Sandboxes may deny even a request for the current nice value. Accept only
     * a permission failure and verify the value remains unchanged in either case.
     */
    const auto priority = GetPriority();
    errno               = 0;
    if (!priority || (!SetPriority(*priority) && errno != EPERM && errno != EACCES) ||
        GetPriority() != priority || SetPriority(100)) {
        return false;
    }

    /*
     * A label change must leave the executable image intact.
     */
    const auto executable = GetExecutablePath();
    if (!name || !SetProcessName("me-test") || GetProcessName() != "me-test" ||
        !SetProcessName(*name) || GetProcessName() != name || GetExecutablePath() != executable) {
        return false;
    }
#endif
#if defined(_WIN32) && !defined(__CYGWIN__)
    /*
     * The Windows CRT accepts only owner read and write bits. A rejected
     * request must leave the active mask intact until we restore it.
     */
    for (const unsigned mask : {0, _S_IREAD, _S_IWRITE, _S_IREAD | _S_IWRITE}) {
        const auto previous = SetFileCreationMask(mask);
        if (!previous) {
            return false;
        }
        const auto invalid = SetFileCreationMask(0001);
        if (SetFileCreationMask(*previous) != mask || invalid) {
            return false;
        }
    }
#else
    /*
     * The soft bound may change, but a finite request cannot exceed the hard ceiling.
     */
    const auto limit = GetResourceLimit(Resource::OPEN_FILES);
    if (!limit || SetSoftResourceLimit(Resource::OPEN_FILES, UINT64_MAX)) {
        return false;
    }
    if (limit->soft_ && *limit->soft_ > 64) {
        const auto reduced = *limit->soft_ - 1;
        if (!SetSoftResourceLimit(Resource::OPEN_FILES, reduced)) {
            return false;
        }
        const auto observed = GetResourceLimit(Resource::OPEN_FILES);
        if (!SetSoftResourceLimit(Resource::OPEN_FILES, limit->soft_) || !observed ||
            observed->soft_ != reduced || observed->hard_ != limit->hard_) {
            return false;
        }
    }

    /*
     * The second exchange verifies the first and restores the original mask.
     */
    const auto previous = SetFileCreationMask(0077);
    if (!previous || SetFileCreationMask(*previous) != 0077) {
        return false;
    }
#endif

    /*
     * SIG_DFL may be null. An engaged optional still permits restoration.
     */
    const auto handler = SetSignalHandler(SIGINT, SIG_IGN);
    if (!handler || SetSignalHandler(SIGINT, *handler) != SIG_IGN) {
        return false;
    }
#endif
    return true;
}

}  // namespace

/**
 * @brief Runs process checks in isolation from the build driver.
 * @return Zero for success or the failed test stage.
 * @throws std::bad_alloc If storage cannot be allocated.
 */
int main() {
    if (!CheckSamples()) {
        std::fputs("Unexpected CPU interval result.\n", stderr);
        return 1;
    }
    if (!CheckQueries()) {
        std::fputs("Inconsistent process identity or resource reading.\n", stderr);
        return 2;
    }
    if (!CheckSettings()) {
        std::fputs("Process settings did not round-trip.\n", stderr);
        return 3;
    }
    return 0;
}
