/**
 * @file font-reader.h
 * @brief Reads face metadata for the lookup index without loading glyph data.
 */

#ifndef XOS_SYSTEM_FONTS_FONT_READER_H
#define XOS_SYSTEM_FONTS_FONT_READER_H

#include "system-fonts.h"

#include <vector>

namespace XOS::SystemFonts::Detail {

/**
 * @brief Associates one parsed face with temporary localized names used only during indexing.
 */
struct Face {
    /**
     * @brief Metadata transferred to the published catalog.
     */
    Font font_;

    /**
     * @brief Localized family names including legacy groupings.
     */
    std::vector<std::string> families_;

    /**
     * @brief Localized full names and PostScript identifiers.
     */
    std::vector<std::string> names_;
};

/**
 * @brief Extracts the named faces of one local file in physical index order.
 * @param path Absolute candidate path borrowed for this read.
 * @return Owned records. Unreadable files and malformed faces contribute no entries.
 * @throws std::bad_alloc If temporary buffers or decoded names cannot be allocated.
 */
[[nodiscard]] std::vector<Face> ReadFaces(const std::filesystem::path& path);

}

#endif
