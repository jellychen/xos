/**
 * @file svg.h
 * @brief Declares a Skia SVG document view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SVG_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SVG_H

#include "view/base/element.h"

#include <optional>

class SkSVGDOM;
class SkStream;

namespace XOS::UI {
namespace Detail { class CanvasLayer; }

/**
 * @brief Renders a vector document through the Skia SVG module.
 */
class SvgView final : public Element {
public:

    /**
     * @brief Construct an empty asset view.
     */
    SvgView();

    /**
     * @brief Release the owned Skia asset.
     */
    ~SvgView() override;

    /** By default the renderer promotes repeatedly painted complex SVGs to device layers. */
    void SetLayerCachingEnabled(std::optional<bool> enabled = std::nullopt);
    /** Whether this source is eligible for caching, subject to device and memory limits. */
    [[nodiscard]] bool IsLayerCachingEnabled() const noexcept {
        return cache_override_.value_or(cache_candidate_);
    }

    /**
     * @brief Set the SVG source, content fit or an inherited Element attribute.
     * @param name Property name.
     * @param value Attribute value.
     * @return True if the attribute was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibleImageRole();
    }

    /**
     * @brief Parse and install an SVG document.
     * @param xml Complete SVG text.
     * @return True when Skia accepted the document.
     */
    [[nodiscard]] bool SetSvg(std::string_view xml);

    /**
     * @brief Parse and install a local SVG file.
     * @param path Local file path.
     * @return True for a valid SVG file.
     */
    [[nodiscard]] bool LoadFile(std::string_view path);

    /**
     * @brief Reuse a packaged icon on this UI thread. Use LoadFile for mutable user files.
     * @param path Absolute asset path whose contents remain fixed for the application lifetime.
     * @return True when the packaged SVG is available.
     */
    [[nodiscard]] bool LoadBundledFile(std::string_view path);

private:

    /**
     * @brief Parse an SVG and record its intrinsic viewport.
     * @param stream Borrowed SVG bytes.
     * @param directory Root for relative assets or empty for embedded assets.
     * @return True when the SVG was accepted.
     */
    bool LoadIcon(std::string_view source, bool bundled);
    bool Load(SkStream& stream, std::string_view directory);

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
     * @brief Skia SVG DOM used during drawing.
     */
    sk_sp<SkSVGDOM> document_;
    std::unique_ptr<Detail::CanvasLayer> layer_;
    std::optional<bool> cache_override_;
    bool cache_candidate_ = false;
    bool painted_ = false;

    bool PaintLayer(SkCanvas& canvas);
    void ResetLayer(bool candidate) noexcept;

    /**
     * @brief Intrinsic viewport from dimensions or viewBox, in logical pixels.
     */
    SkSize natural_ = SkSize::Make(0, 0);

    /**
     * @brief Whether the intrinsic viewport fills both axes of the view.
     */
    bool stretch_ = false;
};

}

#endif
