/**
 * @file system-fonts.cc
 * @brief Builds and publishes the immutable process-wide font index.
 */

#include "system-fonts.h"

#include "catalog.h"

namespace XOS::SystemFonts {

namespace {

/**
 * @brief Synchronizes first use through C++ local static initialization.
 * @return Immutable catalog shared until static teardown.
 * @throws std::bad_alloc If the first successful initialization needs more memory.
 */
[[nodiscard]] const Detail::Catalog& GetCatalog() {
    /*
     * Publication happens only after discovery completes. Later reads need no application lock.
     */
    static const Detail::Catalog kCatalog;
    return kCatalog;
}

}

/**
 * @brief Resolves a path without copying native path storage.
 * @param name UTF-8 face, family or file spelling.
 * @return Borrowed path or an empty path until static teardown.
 * @throws std::bad_alloc If initial discovery cannot allocate the index.
 */
const std::filesystem::path& GetPath(std::string_view name) {
    /*
     * A shared empty path represents all misses without modifying the catalog.
     */
    static const std::filesystem::path kEmpty;
    const auto*                        font = Find(name);
    return font ? font->path_ : kEmpty;
}

/**
 * @brief Rejects empty queries before triggering discovery.
 * @param name UTF-8 query borrowed for this call.
 * @return Immutable face until static teardown, or nullptr if absent.
 * @throws std::bad_alloc If initial discovery cannot allocate the index.
 */
const Font* Find(std::string_view name) {
    return name.empty() ? nullptr : GetCatalog().Lookup(name);
}

/**
 * @brief Shares the same catalog used for name resolution.
 * @return Read-only face view until static teardown.
 * @throws std::bad_alloc If initial discovery cannot allocate the index.
 */
std::span<const Font> List() {
    return GetCatalog().GetFaces();
}

}
