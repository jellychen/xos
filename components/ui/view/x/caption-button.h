/**
 * @file caption-button.h
 * @brief Shared window controls for client-drawn title bars.
 */
#ifndef XOS_UI_VIEW_X_CAPTION_BUTTON_H
#define XOS_UI_VIEW_X_CAPTION_BUTTON_H

#include "../controller/basic/button.h"

namespace XOS::UI {

/** @brief Shared dimensions in logical pixels for three trailing window actions. */
struct CaptionButtonLayout {
    float width_     = 46;
    float height_    = 34;
    float gap_       = 0;
    float icon_size_ = 8.8f;
    float radius_    = 0;
    /** @brief Vertical adjustment of the glyph only, leaving the full title bar clickable. */
    float icon_offset_y_ = 0;

    /** @brief Width of the three targets and their two internal gaps. */
    [[nodiscard]] constexpr float StripWidth() const noexcept {
        return 3 * width_ + 2 * gap_;
    }

    /** @brief Check all dimensions before updating a live title bar. */
    [[nodiscard]] bool IsValid() const noexcept;
};

/** @brief A window action with a pixel-aligned vector mark. */
class CaptionButton final : public Button {
public:
    /** @brief The zoom control switches between maximize and restore. */
    enum class Glyph { Minimize, Zoom, Close };

    /**
     * @brief Create an unthemed system button using the standard button input path.
     * @param glyph Caption symbol.
     * @param action Window action token, or "none" for application-managed commands.
     * @param label Accessible action name.
     */
    CaptionButton(Glyph glyph, const char* action, const char* label);

    /** @brief Apply the target size, glyph size and hover radius to one button. */
    void ApplyLayout(const CaptionButtonLayout& layout);

    /**
     * @brief Refresh the caption without changing its hit area.
     * @param dark True for a dark title bar.
     * @param maximized Whether the restore action is available.
     */
    void Update(bool dark, bool maximized);

protected:
    /** @brief Draw the interaction surface and the centered caption mark. */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

private:
    /** @brief Stable action and current presentation state. */
    Glyph glyph_;
    float icon_offset_y_ = 0;
    bool  dark_    = false;
    bool  restore_ = false;
};

}

#endif
