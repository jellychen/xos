/**
 * @file files.h
 * @brief Collects absolute candidate paths from native catalogs and font directories.
 */

#ifndef XOS_SYSTEM_FONTS_PLATFORM_FILES_H
#define XOS_SYSTEM_FONTS_PLATFORM_FILES_H

#include <filesystem>
#include <set>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Deduplicates paths and fixes tie order before opening files.
 */
using Files = std::set<std::filesystem::path>;

/**
 * @brief Discovers files visible to the current process on the selected platform.
 * @return Owned candidates. Missing font sources contribute no entries.
 * @throws std::bad_alloc If path storage cannot be allocated.
 */
[[nodiscard]] Files Discover();

/**
 * @brief Collects local font files without following directory symlinks.
 * @param files Destination shared by all sources during discovery.
 * @param root Absolute directory to traverse. Missing or inaccessible trees are skipped.
 * @throws std::bad_alloc If traversal or path storage runs out of memory.
 */
void Scan(Files& files, const std::filesystem::path& root);

}

#endif
