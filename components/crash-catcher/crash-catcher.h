/**
 * @file crash-catcher.h
 * @brief Installs process-wide local crash reporting.
 */

#ifndef XOS_CRASH_CATCHER_CRASH_CATCHER_H
#define XOS_CRASH_CATCHER_CRASH_CATCHER_H

#include <filesystem>

namespace XOS::CrashCatcher {

/**
 * @brief Reports whether this build can collect native minidumps.
 * @return False when only C++ termination records are available.
 */
[[nodiscard]] bool HasCrashpad() noexcept;

/**
 * @brief Starts local reporting once, before application threads are launched.
 * @param directory Writable report directory, borrowed during startup.
 * @param handler Trusted executable, empty for a sibling crashpad_handler or in-process capture.
 * @return True after installation. Later calls retain the first successful configuration.
 * @throws std::bad_alloc If startup runs out of memory.
 * @details Call on the startup thread. Reporting lasts until process exit. No uploads are enabled.
 */
[[nodiscard]] bool Start(
    const std::filesystem::path& directory = "crashes",
    const std::filesystem::path& handler   = {});

}

#endif
