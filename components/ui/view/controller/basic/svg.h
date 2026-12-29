/**
 * @file svg.h
 * @brief Declares a Skia SVG document view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SVG_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SVG_H

#include "../../base/element.h"

#include <optional>

class SkSVGDOM;
class SkStream;

namespace XOS::UI {
namespace Detail {
class CanvasLayer;
}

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

    /**
     * @brief By default the renderer promotes repeatedly painted complex SVGs to device layers.
     * @param enabled Layer caching enabled to apply.
     */
    void SetLayerCachingEnabled(std::optional<bool> enabled = std::nullopt);

    /**
     * @brief Whether this source is eligible for caching, subject to device and memory limits.
     * @return True when the svg view is layer caching enabled.
     */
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

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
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
     * @param source Source of the operation.
     * @param bundled Bundled.
     * @return True when the SVG was accepted.
     */
    bool LoadIcon(std::string_view source, bool bundled);

    /**
     * @brief Parse vector data and determine its natural Yoga size.
     * @param stream Borrowed SVG bytes.
     * @param directory Optional relative asset directory.
     * @return True when the parser produces an SVG DOM.
     */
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
     * @brief Parsed document retained for subsequent painting.
     */
    sk_sp<SkSVGDOM> document_;

    /**
     * @brief Exclusively owned layer released with the svg.
     */
    std::unique_ptr<Detail::CanvasLayer> layer_;

    /**
     * @brief Optional caller override of the default layer caching policy.
     */
    std::optional<bool> cache_override_;

    /**
     * @brief Whether measured rendering cost warrants retaining a layer.
     */
    bool cache_candidate_ = false;

    /**
     * @brief Whether the document has already produced a visible frame.
     */
    bool painted_ = false;

    /**
     * @brief Draw the requested layer into the current canvas.
     * @param canvas Canvas borrowed for the drawing operation.
     * @return True if the operation succeeds.
     */
    bool PaintLayer(SkCanvas& canvas);

    /**
     * @brief Invalidate the cached drawing after an asset or scale change.
     * @param candidate Candidate.
     */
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
