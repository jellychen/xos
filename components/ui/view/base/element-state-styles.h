/**
 * @file element-state-styles.h
 * @brief Store common interaction styles inline and allocate optional semantic styles on demand.
 */

#ifndef XOS_UI_VIEW_BASE_ELEMENT_STATE_STYLES_H
#define XOS_UI_VIEW_BASE_ELEMENT_STATE_STYLES_H

#include "../attr/element-state-style.h"
#include "element-state.h"
#include <array>
#include <memory>

namespace XOS::UI::Detail {

/**
 * @brief Store common interaction styles inline and allocate optional semantic styles on demand.
 */
struct ElementStateStyles {
    /**
     * @brief Number of interaction styles stored inline before the first semantic state.
     */
    static constexpr auto basic_count_ = static_cast<std::size_t>(ElementState::SELECTED);

    /**
     * @brief Number of states addressable by ElementState, including semantic overrides.
     */
    static constexpr auto total_count_ = static_cast<std::size_t>(ElementState::ERROR_STATE) + 1;

    /**
     * @brief Inline style slots for high-frequency interaction changes.
     */
    std::array<ElementStateStyle, basic_count_> basic_;

    /**
     * @brief Lazily allocated overrides indexed relative to the first semantic state.
     */
    std::array<std::unique_ptr<ElementStateStyle>, total_count_ - basic_count_> extra_;

    /**
     * @brief Access the value represented by this instance.
     * @param index Zero-based position in the collection.
     * @return Entry at the supplied index.
     */
    const ElementStateStyle& operator[](std::size_t index) const noexcept {
        if (index < basic_count_) {
            return basic_[index];
        }
        static const ElementStateStyle empty{};
        const auto&                    slot = extra_[index - basic_count_];
        return slot ? *slot : empty;
    }

    /**
     * @brief Apply the supplied state to this instance.
     * @param index Zero-based position in the collection.
     * @param style Appearance settings for the control.
     */
    void Set(std::size_t index, const ElementStateStyle& style) {
        if (index < basic_count_) {
            basic_[index] = style;
            return;
        }
        auto& slot = extra_[index - basic_count_];
        if (slot) {
            *slot = style;
        } else {
            slot = std::make_unique<ElementStateStyle>(style);
        }
    }
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_BASE_ELEMENT_STATE_STYLES_H
