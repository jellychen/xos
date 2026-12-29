/**
 * @file install.h
 * @brief Shares installation settings between interactive and unattended Windows installs.
 */

#ifndef XOS_SETUPMAN_WINDOWS_INSTALL_H
#define XOS_SETUPMAN_WINDOWS_INSTALL_H

#include "../paths.h"

#include <cstdint>
#include <functional>
#include <map>

namespace XOS::SetupMan::Detail {

/**
 * @brief Own the validated wizard metadata and editable choices for one installation.
 */
struct Installation {
    /**
     * @brief Running installer and the relative launch target inside its payload.
     */
    fs::path archive_;
    fs::path entry_;

    /**
     * @brief Display name and version for the installer window.
     */
    std::wstring name_;
    std::wstring version_;

    /**
     * @brief Resolved UI captions for the current Windows display language.
     */
    std::map<std::string, std::wstring> labels_;

    /**
     * @brief Use the dark window palette chosen by the package author.
     */
    bool dark_ = false;

    /**
     * @brief Absolute install location selected by the user.
     */
    fs::path directory_;

    /**
     * @brief User profile shortcut selections and presence of a bundled ICO.
     */
    bool desktop_ = false;
    bool menu_    = false;
    bool icon_    = false;

    /**
     * @brief Uncompressed file size for progress and disk space checks.
     */
    std::uint64_t bytes_ = 0;
};

/**
 * @brief Inspect the running executable and validate all member names.
 * @return Owned configuration with user environment variables expanded.
 * @throws std::exception For invalid or incomplete installers.
 */
[[nodiscard]] Installation ReadInstallation();

/**
 * @brief Install into an absent or empty directory and create current-user shortcuts.
 * @param plan Choices borrowed until completion.
 * @param progress Synchronous percentage callback on this thread, empty for silent installs.
 * @throws std::exception On filesystem, decompression or shortcut failure.
 */
void Install(const Installation& plan, const std::function<void(int)>& progress);

}

#endif
