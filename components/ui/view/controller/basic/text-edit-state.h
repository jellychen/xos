/**
 * @file text-edit-state.h
 * @brief Keep committed text and both endpoints of a text selection.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_BASIC_TEXT_EDIT_STATE_H
#define XOS_UI_VIEW_CONTROLLER_BASIC_TEXT_EDIT_STATE_H

#include <cstddef>
#include <string>

namespace XOS::UI::Detail {

/**
 * @brief Keep committed text and both endpoints of a text selection.
 */
struct TextEditState {
    /**
     * @brief Committed document text.
     */
    std::u16string text_;

    /**
     * @brief Selection anchor at this edit.
     */
    std::size_t anchor_ = 0;

    /**
     * @brief Caret endpoint at this edit.
     */
    std::size_t caret_ = 0;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_CONTROLLER_BASIC_TEXT_EDIT_STATE_H
