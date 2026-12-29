/**
 * @file image.h
 * @brief Declares a Skia-backed raster image view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_IMAGE_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_IMAGE_H

#include "../../base/element.h"

#include <optional>

class SkImage;
class SkColorFilter;

namespace XOS::UI {

/**
 * @brief Displays a raster image fitted into its Yoga rectangle.
 */
class ImageView final : public Element {
public:

    /**
     * @brief Construct an empty asset view.
     */
    ImageView();

    /**
     * @brief Release the owned Skia asset.
     */
    ~ImageView() override;

    /**
     * @brief Set src, object-fit or an inherited Element attribute.
     * @param name Property name.
     * @param value Attribute value.
     * @return True if the attribute was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibleImageRole();
    }

    /**
     * @brief Fit the image to the whole viewport and crop centered overflow.
     * @param cover True to cover, false to contain the whole image.
     */
    void SetCover(bool cover) noexcept;

    /**
     * @brief Scaling rule used to map source pixels into the available bounds.
     */
    enum class Fit {
        /**
         * @brief Scale uniformly until the entire source fits.
         */
        CONTAIN,

        /**
         * @brief Scale uniformly until the destination is filled, clipping excess content.
         */
        COVER,

        /**
         * @brief Stretch the source to both destination dimensions.
         */
        FILL,

        /**
         * @brief Tile fit for the image.
         */
        TILE
    };

    /**
     * @brief Update the fit.
     * @param mode Mode for fit.
     */
    void SetFit(Fit mode) noexcept;

    /**
     * @brief Set the normalized focal position for contain and cover, centered by default.
     * @param position Location within the target.
     * @return True if the change to object position was accepted.
     */
    bool SetObjectPosition(SkPoint position) noexcept;

    /**
     * @brief Retain a filter for all image modes, or clear it with nullptr.
     * @param filter Filter for color filter.
     */
    void SetColorFilter(sk_sp<SkColorFilter> filter);

    /**
     * @brief Replace the display image.
     * @param image Owned image or null to clear.
     */
    void SetImage(sk_sp<SkImage> image);

    /**
     * @brief Decode an image from a local file.
     * @param path Local image path.
     * @return True when the file provided an image.
     */
    [[nodiscard]] bool LoadFile(std::string_view path);

private:

    /**
     * @brief Measure the current asset for Yoga.
     * @return Natural logical dimensions, or zero before loading.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Draw the current content through Skia.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical content area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Current Skia image, shared with its resource owner.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Fit used by the image.
     */
    Fit fit_ = Fit::CONTAIN;

    /**
     * @brief Position of the current item within its coordinate system.
     */
    SkPoint position_{0.5f, 0.5f};

    /**
     * @brief Tile used by the image.
     */
    sk_sp<SkShader> tile_;

    /**
     * @brief Filter used by the image.
     */
    sk_sp<SkColorFilter> filter_;

    /**
     * @brief Color applied when compositing the content.
     */
    std::optional<SkColor> tint_;
};

}

#endif
