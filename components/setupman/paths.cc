/**
 * @file paths.cc
 * @brief Validates archive names and manages same-volume staging directories.
 */

#include "paths.h"

#include <algorithm>
#include <cctype>
#include <random>
#include <stdexcept>

namespace XOS::SetupMan::Detail {

/**
 * @brief Convert UTF-8 bytes to the platform's filesystem encoding.
 * @param value UTF-8 name.
 * @return Owned native path.
 * @throws std::exception If conversion fails.
 */
fs::path Path(std::string_view value) {
    return fs::path(std::u8string(value.begin(), value.end()));
}

/**
 * @brief Convert native separators and characters for archive headers.
 * @param path Filesystem path.
 * @return Owned generic UTF-8 path.
 * @throws std::exception If conversion fails.
 */
std::string Utf8(const fs::path& path) {
    /*
     * char8_t keeps the conversion independent of the Windows code page.
     */
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

/**
 * @brief Stop the current operation when its precondition fails.
 * @param condition Required invariant.
 * @param message Explanation for the command line or wizard.
 * @throws std::runtime_error On failure.
 */
void Require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Validate components without normalizing away forbidden names.
 * @param name Relative archive path.
 * @param windows Enforce Windows filename rules even during a cross-build.
 * @throws std::runtime_error For ambiguous or unsafe paths.
 */
void CheckRelative(std::string_view name, bool windows) {
    /*
     * Both separators can become directory separators on Windows. Reject alternate
     * spellings before constructing a native path.
     */
    const auto error = "Invalid relative path: " + std::string(name);
    Require(
        name.find('\\') == name.npos &&
            std::none_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }),
        error);
    while (true) {
        /*
         * Empty components also catch leading, trailing and repeated separators.
         */
        const auto next = name.find('/');
        const auto part = name.substr(0, next);
        Require(!part.empty() && part != "." && part != ".." && part.find(':') == part.npos, error);
        if (windows) {
            Require(
                part.find_first_of("<>\"|?*") == part.npos && part.back() != '.' &&
                    part.back() != ' ',
                error);

            /*
             * Device names are reserved even with an extension.
             */
            auto stem = std::string(part.substr(0, part.find('.')));
            for (auto& byte : stem) {
                byte = static_cast<char>(std::toupper(static_cast<unsigned char>(byte)));
            }
            Require(
                stem != "CON" && stem != "PRN" && stem != "AUX" && stem != "NUL" &&
                    !(stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) &&
                      stem[3] >= '0' && stem[3] <= '9'),
                error);
        }
        if (next == name.npos) {
            return;
        }
        name.remove_prefix(next + 1);
    }
}

/**
 * @brief Claim a new directory without adopting an existing tree.
 * @param parent Destination parent.
 * @throws std::exception On filesystem or random source failure.
 */
Workspace::Workspace(const fs::path& parent) {
    fs::create_directories(parent);

    /*
     * A collision must never give this object ownership of someone else's files.
     */
    std::random_device random;
    for (int attempt = 0; attempt < 16; ++attempt) {
        root_ = parent / (".setupman-" + std::to_string(random()));
        if (fs::create_directory(root_)) {
            return;
        }
    }
    throw std::runtime_error("Cannot reserve temporary directory");
}

/**
 * @brief Discard unpublished files without masking the original exception.
 */
Workspace::~Workspace() {
    /*
     * Cleanup is best effort while unwinding an I/O error.
     */
    std::error_code ignored;
    fs::remove_all(root_, ignored);
}

/**
 * @brief Get the unique directory for this operation.
 * @return Borrowed path valid until destruction.
 */
const fs::path& Workspace::Root() const noexcept {
    return root_;
}

}
