/**
 * @file crash-catcher.cc
 * @brief Starts the target platform's Crashpad client with local storage.
 */

#include "crash-catcher.h"

#include <client/crashpad_client.h>
#include <util/misc/paths.h>

namespace XOS::CrashCatcher {

#if !defined(CRASH_CATCHER_IOS)
namespace {

/**
 * @brief Resolves the helper relative to the program, independent of the working directory.
 * @return The sibling executable path or an empty path if discovery fails.
 */
std::filesystem::path DefaultHandler() {
    /*
     * Crashpad returns the native executable name, including wide characters on Windows.
     */
    base::FilePath executable;
    if (!crashpad::Paths::Executable(&executable)) {
        return {};
    }
#ifdef _WIN32
    return std::filesystem::path(executable.value()).parent_path() / "crashpad_handler.exe";
#else
    return std::filesystem::path(executable.value()).parent_path() / "crashpad_handler";
#endif
}

}
#endif

/**
 * @brief Identifies the linked native client.
 * @return Always true in this translation unit.
 */
bool HasCrashpad() noexcept {
    return true;
}

/**
 * @brief Installs the local handler during single-threaded startup.
 * @param directory Borrowed database location.
 * @param handler Borrowed helper path or empty for platform defaults.
 * @return False if storage or the handler cannot be initialized.
 * @throws std::bad_alloc If path or client allocation fails.
 */
bool Start(const std::filesystem::path& directory, const std::filesystem::path& handler) {
    /*
     * Successful installation owns process-wide exception hooks until exit.
     */
    static bool started = false;
    if (started || directory.empty()) {
        return started;
    }

    /*
     * Resolve paths before launching a helper that may have a different working directory.
     */
    std::error_code error;
    const auto      database = std::filesystem::absolute(directory, error);
    if (error) {
        return false;
    }
    std::filesystem::create_directories(database, error);
    if (error) {
        return false;
    }

    /*
     * iOS defers conversion of intermediate reports until the next launch.
     */
    const base::FilePath storage(database.native());
#if defined(CRASH_CATCHER_IOS)
    if (!handler.empty()) {
        return false;
    }
    started = crashpad::CrashpadClient::StartCrashpadInProcessHandler(storage, {}, {}, {});
    if (started) {
        crashpad::CrashpadClient::ProcessIntermediateDumps();
    }
#else
    /*
     * Reject missing helpers even on Android, where execution is deferred until a crash.
     */
    const auto program =
        handler.empty() ? DefaultHandler() : std::filesystem::absolute(handler, error);
    if (error || !std::filesystem::is_regular_file(program, error)) {
        return false;
    }

    /*
     * Keep the client alive and leave the server URL and proxy empty for local capture.
     */
    static crashpad::CrashpadClient client;
    const base::FilePath            helper(program.native());
#if defined(CRASH_CATCHER_ANDROID)
    started = client.StartHandlerAtCrash(helper, storage, {}, {}, {}, {}, {});
#else
    started = client.StartHandler(helper, storage, {}, {}, {}, {}, {}, true, false);
#endif
#endif
    return started;
}

}
