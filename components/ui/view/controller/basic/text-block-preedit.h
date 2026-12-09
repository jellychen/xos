/**
 * @file text-block-preedit.h
 * @brief Holds a replacement display block while an input method owns a candidate.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_BLOCK_PREEDIT_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_TEXT_BLOCK_PREEDIT_H

#include <cstddef>
#include <string>

namespace XOS::UI::Detail {

/**
 * @brief Temporarily replaces one visible text block without mutating indexed committed text.
 */
struct TextBlockPreedit {
    /**
     * @brief Ordinal of the block in the committed paragraph index.
     */
    std::size_t index_ = 0;

    /**
     * @brief Complete display value of the affected block, including the candidate.
     */
    std::u16string text_;

    /**
     * @brief Logical height to restore when the preedit leaves the block.
     */
    float committed_height_ = 0;
};

}

#endif
