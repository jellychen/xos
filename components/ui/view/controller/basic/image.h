/**
 * @file image.h
 * @brief Declares a Skia-backed raster image view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_IMAGE_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_IMAGE_H

#include "view/base/element.h"

class SkImage;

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
     * @brief Fit the image to the whole viewport and crop centered overflow.
     * @param cover True to cover, false to contain the whole image.
     */
    void SetCover(bool cover) noexcept;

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
     * @brief True when the drawable should cover the viewport.
     */
    bool cover_ = false;
};

}

#endif
