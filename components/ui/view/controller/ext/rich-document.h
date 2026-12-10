/**
 * @file rich-document.h
 * @brief Owns a prepared rich document independently of any UI control.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DOCUMENT_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_RICH_DOCUMENT_H

#include "rich-delta.h"

#include <optional>

namespace XOS::UI {

/**
 * @brief Validated native rich text that can be parsed off the window thread.
 */
class RichDocument final {
public:

    /**
     * @brief Parse the complete document without requiring a view or application.
     * @param json Insert-only rich Delta JSON.
     * @return Owned snapshot, or no value for a malformed document.
     */
    [[nodiscard]] static std::optional<RichDocument> ParseDelta(std::string_view json);

    /**
     * @brief Read the prepared document's logical length.
     * @return Number of UTF-16 units including image markers.
     */
    [[nodiscard]] std::size_t GetLength() const noexcept;

private:

    friend class RichEditor;
    friend class RichText;

    /**
     * @brief UTF-16 text ready for native layout.
     */
    std::u16string text_;

    /**
     * @brief Resolved formatting and attachments in document order.
     */
    std::vector<Detail::RichDeltaSpan> spans_;
};

}

#endif
