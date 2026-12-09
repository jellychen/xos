/**
 * @file rich-document.cc
 * @brief Prepares rich document data outside the view's UI session.
 */

#include "rich-document.h"

namespace XOS::UI {

/**
 * @brief Decode and resolve a Delta before passing it to a view.
 * @param json Complete insert-only Delta document.
 * @return Prepared document when all insertions validated.
 */
std::optional<RichDocument> RichDocument::ParseDelta(std::string_view json) {
    RichDocument document;
    if (!Detail::ParseRichDelta(json, document.text_, document.spans_)) {
        return std::nullopt;
    }
    return document;
}

/**
 * @brief Report the size of the prepared UTF-16 document.
 * @return Logical document length.
 */
std::size_t RichDocument::GetLength() const noexcept {
    return text_.size();
}

}
