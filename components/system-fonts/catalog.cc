/**
 * @file catalog.cc
 * @brief Resolves competing file, family and face names during discovery.
 */

#include "catalog.h"

#include "font-reader.h"
#include "platform/files.h"

#include <algorithm>
#include <utility>

namespace XOS::SystemFonts::Detail {

namespace {

/**
 * @brief Ranks regular faces ahead of other styles for shared family names.
 * @param style Preferred subfamily from the font.
 * @return Relative preference within a name category.
 */
[[nodiscard]] int RankStyle(std::string_view style) noexcept {
    /*
     * Families use several conventions for their default upright design.
     */
    constexpr Name kEqual;
    if (kEqual(style, "Regular") || kEqual(style, "Normal") || kEqual(style, "Roman")) {
        return 3;
    }
    if (kEqual(style, "Book") || style.empty()) {
        return 2;
    }
    return kEqual(style, "Medium") ? 1 : 0;
}

/**
 * @brief Converts a native filename to an owned UTF-8 lookup key.
 * @param path Filename or stem without its parent directory.
 * @return Owned UTF-8 spelling.
 * @throws std::bad_alloc If the key cannot be allocated.
 */
[[nodiscard]] std::string FileKey(const std::filesystem::path& path) {
    /*
     * Preserve UTF-8 code units when crossing the C++20 char8_t boundary.
     */
    const auto text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

}

/**
 * @brief Reads each distinct path once and indexes every readable face.
 * @throws std::bad_alloc If catalog storage cannot be allocated.
 */
Catalog::Catalog() {
    /*
     * Reserve for the single-face case. Collection members use stable integer positions.
     */
    const auto files = Discover();
    fonts_.reserve(files.size());
    names_.reserve(files.size() * 6);
    for (const auto& path : files) {
        /*
         * Avoid filename aliases for corrupt or inaccessible files.
         */
        auto faces = ReadFaces(path);
        if (faces.empty()) {
            continue;
        }

        /*
         * Preserve collection order. Exact face names outrank family names and file aliases.
         */
        Add(FileKey(path.filename()), 0);
        Add(FileKey(path.stem()), 0);
        for (auto& face : faces) {
            /*
             * File aliases resolve to the first member. Textual names also consider style.
             */
            const int rank = RankStyle(face.font_.style_);
            for (const auto& family : face.families_) {
                Add(family, 4 + rank);
            }

            /*
             * A face can repeat hundreds of localized names. Bound each disambiguation
             * search to logarithmic comparisons even for unusually large name tables.
             */
            std::sort(face.families_.begin(), face.families_.end());
            for (const auto& name : face.names_) {
                /*
                 * A full name identical to a family is ambiguous, especially for UI variants.
                 * Keep the regular member eligible for that spelling.
                 */
                if (!std::binary_search(face.families_.begin(), face.families_.end(), name)) {
                    Add(name, 8 + rank);
                }
            }
            fonts_.push_back(std::move(face.font_));
        }
    }
}

}
