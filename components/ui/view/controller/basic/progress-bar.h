/**
 * @file progress-bar.h
 * @brief Declares a determinate progress display.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_PROGRESS_BAR_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_PROGRESS_BAR_H

#include "../../../backend/accessibility-node.h"
#include "../../base/element.h"

namespace XOS::UI {

/**
 * @brief Paints normalized progress and provides the shared presentation for a slider.
 */
class ProgressBar : public Element {
public:

    /**
     * @brief Create a determinate indicator that updates on value changes.
     */
    ProgressBar();

    /**
     * @brief Apply value, progress-color, track-color and inherited attributes.
     * @param name Attribute name.
     * @param value Attribute token.
     * @return True for a recognized valid property.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Set a normalized progress value.
     * @param value Finite fraction, clamped to the interval from zero to one.
     */
    void SetValue(float value);

    /**
     * @brief Report the currently displayed progress fraction.
     * @return Value between zero and one.
     */
    [[nodiscard]] float GetValue() const noexcept;

protected:

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::PROGRESS_BAR;
    }

    /**
     * @brief Populate the semantic description consumed by the platform accessibility bridge.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override {
        node.value_ = static_cast<double>(GetValue());
    }

    /**
     * @brief Publish a committed normalized value to DOM or control-specific listeners.
     * @param value Current fraction from zero to one.
     */
    virtual void OnValueChanged(float value);

    /**
     * @brief Provide a natural logical progress indicator size.
     * @return Intrinsic width and height in logical pixels.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Paint the track and completed fraction.
     * @param canvas Borrowed Skia canvas.
     * @param bounds Logical progress view bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Return the themed color of the completed portion.
     * @return sRGB progress color.
     */
    [[nodiscard]] SkColor GetProgressColor() const noexcept;

    /**
     * @brief Opt-in raised surface for compact desktop controls.
     * @return True if the current style draws relief.
     */
    [[nodiscard]] bool HasRelief() const noexcept {
        return relief_;
    }

private:

    /**
     * @brief Whether relief is active for the progress bar.
     */
    bool relief_ = false;

    /**
     * @brief Displayed progress fraction from zero to one.
     */
    float value_ = 0;

    /**
     * @brief Maximum track thickness in logical pixels.
     */
    float track_height_ = 6;

    /**
     * @brief Completed portion of the track.
     */
    SkColor progress_ = SkColorSetRGB(43, 101, 214);

    /**
     * @brief Unfilled portion of the track.
     */
    SkColor track_ = SkColorSetRGB(216, 222, 233);
};

}

#endif
