/**
 * @file caption-button.h
 * @brief Shared window controls for client-drawn title bars.
 */

#ifndef XOS_UI_VIEW_X_CAPTION_BUTTON_H
#define XOS_UI_VIEW_X_CAPTION_BUTTON_H

#include "../controller/basic/button.h"

namespace XOS::UI {

/**
 * @brief Shared dimensions in logical pixels for three trailing window actions.
 */
struct CaptionButtonLayout {
    /**
     * @brief Width of each clickable caption target in logical pixels.
     */
    float width_ = 46;

    /**
     * @brief Height of each target from the top of the title bar in logical pixels.
     */
    float height_ = 34;

    /**
     * @brief Empty horizontal space between adjacent targets in logical pixels.
     */
    float gap_ = 0;

    /**
     * @brief Side length of the centered vector mark in logical pixels.
     */
    float icon_size_ = 8.8f;

    /**
     * @brief Corner radius of the hover fill. Zero extends the highlight to the edges.
     */
    float radius_ = 0;

    /**
     * @brief Vertical correction for the glyph without shifting the clickable area.
     */
    float icon_offset_y_ = 0;

    /**
     * @brief Width of the three targets and their two internal gaps.
     * @return Total caption width in logical pixels, including both gaps.
     */
    [[nodiscard]] constexpr float StripWidth() const noexcept {
        return 3 * width_ + 2 * gap_;
    }

    /**
     * @brief Check all dimensions before updating a live title bar.
     * @return True when the caption button layout is valid.
     */
    [[nodiscard]] bool IsValid() const noexcept;
};

/**
 * @brief A window action with a pixel-aligned vector mark.
 */
class CaptionButton final : public Button {
public:

    /**
     * @brief The zoom control switches between maximize and restore.
     */
    enum class Glyph {
        /**
         * @brief Send the window to the taskbar.
         */
        MINIMIZE,

        /**
         * @brief Toggle between maximized and restored window bounds.
         */
        ZOOM,

        /**
         * @brief Request dismissal of the current window.
         */
        CLOSE
    };

    /**
     * @brief Create an unthemed system button using the standard button input path.
     * @param glyph Caption symbol.
     * @param action Window action token, or "none" for application-managed commands.
     * @param label Accessible action name.
     */
    CaptionButton(Glyph glyph, const char* action, const char* label);

    /**
     * @brief Apply the target size, glyph size and hover radius to one button.
     * @param layout Layout.
     */
    void ApplyLayout(const CaptionButtonLayout& layout);

    /**
     * @brief Refresh the caption without changing its hit area.
     * @param dark True for a dark title bar.
     * @param maximized Whether the restore action is available.
     */
    void Update(bool dark, bool maximized);

protected:

    /**
     * @brief Draw the interaction surface and the centered caption mark.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

private:

    /**
     * @brief Stable action and current presentation state.
     */
    Glyph glyph_;

    /**
     * @brief Vertical correction for the glyph without shifting the clickable area.
     */
    float icon_offset_y_ = 0;

    /**
     * @brief Whether icons use the high-contrast palette for dark title bars.
     */
    bool dark_ = false;

    /**
     * @brief True to show overlapping restore rectangles instead of the maximize square.
     */
    bool restore_ = false;
};

}

#endif
