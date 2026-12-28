/**
 * @file system-fonts.h
 * @brief Looks up readable local font files by UTF-8 name.
 */

#ifndef XOS_SYSTEM_FONTS_SYSTEM_FONTS_H
#define XOS_SYSTEM_FONTS_SYSTEM_FONTS_H

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::SystemFonts {

/**
 * @brief Describes one physical face in the immutable system font catalog.
 * @details List() and Find() lend these records to readers on any thread until static teardown.
 */
struct Font {
    /**
     * @brief Absolute native path opened successfully during discovery.
     */
    std::filesystem::path path_;

    /**
     * @brief Zero-based face index in a collection, or zero for a single face.
     */
    std::uint32_t index_ = 0;

    /**
     * @brief Preferred UTF-8 family name.
     */
    std::string family_;

    /**
     * @brief Preferred UTF-8 subfamily, empty when unspecified.
     */
    std::string style_;

    /**
     * @brief UTF-8 full name, empty when unspecified.
     */
    std::string full_name_;

    /**
     * @brief PostScript identifier, empty when unspecified.
     */
    std::string postscript_name_;

    /** @brief UTF-8 family aliases with Windows language IDs, or zero for other platforms. */
    std::vector<std::pair<std::uint16_t, std::string>> family_names_;
};

/**
 * @brief Resolves a name to a native path suitable for std::ifstream.
 * @param name UTF-8 family, full name, PostScript name, filename or stem. ASCII case is ignored.
 * @return Borrowed absolute path or an empty path on a miss. Valid until static teardown.
 * @throws std::bad_alloc If initial catalog construction runs out of memory.
 * @details Thread-safe. Discovery runs once. Use Find() when a collection index is needed.
 */
[[nodiscard]] const std::filesystem::path& GetPath(std::string_view name);

/**
 * @brief Selects a face by name, preferring regular styles for family queries.
 * @param name Same UTF-8 spelling and matching rules as GetPath().
 * @return Borrowed immutable face until static teardown, or nullptr on a miss.
 * @throws std::bad_alloc If initial catalog construction runs out of memory.
 * @details Concurrent lookups share one read-only index. Unknown names never select a fallback.
 */
[[nodiscard]] const Font* Find(std::string_view name);

/**
 * @brief Enumerates the readable faces discovered on first use in path and face order.
 * @return Shared immutable view until static teardown, empty if no files were accessible.
 * @throws std::bad_alloc If initial catalog construction runs out of memory.
 * @details Safe on any thread. Subsequent installation or removal does not update this snapshot.
 */
[[nodiscard]] std::span<const Font> List();

}

#endif
