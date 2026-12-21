/**
 * @file skia-view.h
 * @brief A retained View Tree node drawn into a device-backed Skia canvas.
 */

#ifndef NXR_RENDER_VIEW_SKIA_VIEW_H
#define NXR_RENDER_VIEW_SKIA_VIEW_H

#include "skia-painter.h"
#include "view.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Paint a 2D layer in view-local logical coordinates on the renderer's submission thread.
 *
 * Add it to a ViewGroup and use SetBounds and SetFilters as with a SceneView.
 * Use Isolated::Draw for explicit paints or supply a painter for Isolated::Render.
 */
class SkiaView final : public View {
public:

    /**
     * @brief Callback that paints one frame using the borrowed Skia canvas.
     */
    using Painter = SkiaPainter;

    /**
     * @brief Create an empty layer whose content is supplied by Isolated::Draw.
     */
    SkiaView() = default;

    /**
     * @brief Retain a painter invoked by Isolated::UpdateView and the Render convenience API.
     */
    explicit SkiaView(Painter painter) : painter_(std::move(painter)) {
        if (!painter_) {
            throw std::invalid_argument("SkiaView requires a painter");
        }
    }

    /**
     * @brief Invoke the painter with the backend-owned canvas for this layer.
     */
    void Paint(SkCanvas& canvas) const {
        if (painter_) {
            painter_(canvas);
        }
    }

    /**
     * @brief Borrow the optional automatic painter for the duration of an update.
     */
    [[nodiscard]] const Painter& GetPainter() const noexcept {
        return painter_;
    }

private:

    /**
     * @brief Drawing commands or state captured by the application callback.
     */
    Painter painter_;
};

}  // namespace XOS::Nerion
#endif
