/**
 * @file files.cc
 * @brief Collects Unix system fonts and XDG font trees without a runtime library dependency.
 */

#include "../files.h"

#include <cstdlib>
#include <string_view>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Enumerates standard, XDG and target-specific directories in the current namespace.
 * @return Owned paths from all readable local font trees.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
Files Discover() {
    /*
     * Cover both base system and package-manager installations, including minimal images
     * without a font service. Directory aliases are deduplicated by path.
     */
    Files files;
    Scan(files, "/usr/share/fonts");
    Scan(files, "/usr/local/share/fonts");
    Scan(files, "/usr/share/X11/fonts");
    Scan(files, "/usr/local/lib/X11/fonts");
    for (const auto* root : {XOS_SYSTEM_FONTS_DIRS}) {
        Scan(files, root);
    }

    /*
     * XDG_DATA_DIRS is colon-separated. Ignore empty and relative entries so discovery
     * never depends on the current working directory.
     */
    if (const auto* value = std::getenv("XDG_DATA_DIRS")) {
        /*
         * Borrow the environment value only during the initial scan.
         */
        std::string_view remaining(value);
        while (!remaining.empty()) {
            /*
             * Only absolute entries name a data root.
             */
            const auto separator = remaining.find(':');
            if (remaining.front() == '/') {
                Scan(files, std::filesystem::path(remaining.substr(0, separator)) / "fonts");
            }
            if (separator == std::string_view::npos) {
                break;
            }
            remaining.remove_prefix(separator + 1);
        }
    }

    /*
     * Use the account's default data folder only when there is no absolute override.
     */
    const auto* home = std::getenv("HOME");
    const auto* data = std::getenv("XDG_DATA_HOME");
    if (data && *data == '/') {
        Scan(files, std::filesystem::path(data) / "fonts");
    } else if (home && *home == '/') {
        Scan(files, std::filesystem::path(home) / ".local/share/fonts");
    }
    if (home && *home == '/') {
        Scan(files, std::filesystem::path(home) / ".fonts");
    }
    return files;
}

}
