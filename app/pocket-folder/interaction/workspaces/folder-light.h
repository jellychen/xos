/**
 * @file folder-light.h
 * @brief Soft backdrop for the workspace inspector's flat folder graphic.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_WORKSPACES_FOLDER_LIGHT_H
#define APP_POCKET_FOLDER_INTERACTION_WORKSPACES_FOLDER_LIGHT_H

#include <components/ui/view/base/element.h>
#include <include/core/SkCanvas.h>
#include <include/core/SkPaint.h>
#include <include/effects/SkGradientShader.h>

namespace XOS::PocketFolder {

/**
 * @brief Cache both glows independently of the desktop SVG renderer.
 */
class FolderLight final : public UI::Element {
public:

    /**
     * @brief Match the two elliptical light sources in the design.
     */
    FolderLight() {
        const SkColor blue[]{0x4f248aff, 0x00248aff};
        const SkColor violet[]{0x368163ff, 0x008163ff};
        blue_.setShader(
            SkGradientShader::MakeRadial({92, 76}, 118, blue, nullptr, 2, SkTileMode::kClamp));
        violet_.setShader(
            SkGradientShader::MakeRadial({200, 58}, 127, violet, nullptr, 2, SkTileMode::kClamp));
    }

private:

    /**
     * @brief Paint without covering the panels next to the inspector.
     * @param canvas Local drawing surface.
     * @param bounds Inspector header rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        canvas.save();
        canvas.clipRect(bounds);
        canvas.translate(92, 0);
        canvas.scale(144.f / 118, 1);
        canvas.translate(-92, 0);
        canvas.drawPaint(blue_);
        canvas.restore();
        canvas.drawRect(bounds, violet_);
    }

    // Reused during hover and animated selection.
    SkPaint blue_, violet_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_WORKSPACES_FOLDER_LIGHT_H
