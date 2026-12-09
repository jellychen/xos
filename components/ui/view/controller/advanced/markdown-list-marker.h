/**
 * @file markdown-list-marker.h
 * @brief Stores the first line and indentation of a Markdown list item.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_LIST_MARKER_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_LIST_MARKER_H

#include <cstddef>
#include <optional>
#include <string_view>

namespace XOS::UI::Detail {

/**
 * @brief Source marker and indentation used for one bullet or ordered list item.
 */
struct MarkdownListMarker {
    /**
     * @brief Bullet character, dot or closing parenthesis.
     */
    char delimiter_;

    /**
     * @brief Ordered starting number, or absent for a bullet.
     */
    std::optional<unsigned> number_;

    /**
     * @brief Content indentation expected on subsequent physical lines.
     */
    std::size_t width_;

    /**
     * @brief First line content after the marker and its spacing, borrowed from the source.
     */
    std::string_view first_line_;
};

}

#endif
