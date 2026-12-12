/**
 * @file renderer.h
 * @brief Device-space solid geometry submission for the Picasso canvas.
 */

#ifndef XOS_PICASSO_XPU_CORE_RENDERER_H
#define XOS_PICASSO_XPU_CORE_RENDERER_H

#include "../backend/device.h"
#include "../../geometry/affine.h"
#include "../../geometry/path-operation.h"

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Batch resolved Picasso draws for one offscreen device on its owning thread.
 */
class Renderer final {
public:

    /**
     * @brief Open the selected device.
     * @param width Horizontal pixels.
     * @param height Vertical pixels.
     * @param host Optional borrowed context valid until destruction.
     * @throws std::invalid_argument For inconsistent context or dimensions.
     * @throws std::runtime_error On initialization failure.
     */
    Renderer(int width, int height, const HostContext& host);

    /**
     * @brief Invalidate external GLES state.
     */
    void ResetStatus() noexcept {
        device_->ResetStatus();
    }

    /**
     * @brief Identify the native graphics API.
     * @return Concrete device API.
     */
    [[nodiscard]] Backend GetBackend() const noexcept {
        return device_->GetBackend();
    }

    /**
     * @brief Discard all pending draws before a full replacement.
     * @param color Premultiplied ARGB.
     */
    void Clear(std::uint32_t color) noexcept {
        placements_.clear();
        bands_.clear();
        clear_ = color;
    }

    /**
     * @brief Append ordered fill triangles or feather strips.
     * @param path Borrowed user-space outline.
     * @param placement Local to device transform.
     * @param clip Optional device clip with winding fill.
     * @param rule Interior selection.
     * @param smooth Whether to interpolate edge coverage.
     * @param tolerance Curve error in pixels.
     * @param color Premultiplied source after opacity.
     * @throws std::invalid_argument For invalid geometry.
     * @throws std::length_error For excessive subdivision.
     */
    void Draw(
        const Path&   path,
        const Affine& placement,
        const Path*   clip,
        FillRule      rule,
        bool          smooth,
        double        tolerance,
        std::uint32_t color);

    /**
     * @brief Append an axis-aligned fill without building a path.
     * @param rectangle Signed user-space rectangle.
     * @param transform Scale and translation.
     * @param smooth Whether to integrate fractional coverage.
     * @param color Premultiplied source after opacity.
     * @throws std::invalid_argument For invalid coordinates.
     */
    void DrawRect(Rect rectangle, const Affine& transform, bool smooth, std::uint32_t color);

    /**
     * @brief Submit all pending commands.
     * @throws std::runtime_error On GPU failure.
     */
    void Flush();

    /**
     * @brief Wait for submitted work.
     * @throws std::runtime_error On device failure.
     */
    void Wait() {
        Flush();
        device_->Wait();
    }

    /**
     * @brief Synchronize the GPU into a matching native raster.
     * @param image Borrowed destination.
     * @throws std::runtime_error On device failure.
     */
    void Read(Image& image) {
        Flush();
        device_->Read(image);
    }

private:

    /**
     * @brief Physical target extent in pixels.
     */
    int width_, height_;

    /**
     * @brief Conversion factors from pixels to clip distances.
     */
    double scale_x_, scale_y_;

    /**
     * @brief Queue and retained color attachment.
     */
    std::unique_ptr<Device> device_;

    /**
     * @brief Pending clear color or load the retained surface when absent.
     */
    std::optional<std::uint32_t> clear_{0};

    /**
     * @brief Ordered upload storage retained across frames.
     */
    std::vector<Instance> bands_;

    /**
     * @brief Last complete, unclipped mesh and its command snapshot for translated draws.
     */
    std::vector<Instance> mesh_;

    /**
     * @brief Pending translations stored separately until a different primitive arrives.
     */
    std::vector<Placement> placements_;

    /**
     * @brief Materialize pending placements before changing the mesh or mixing draw types.
     * @throws std::length_error For an oversized vertex stream.
     */
    void ExpandPlacements();

    /**
     * @brief Last retained source path, compared by value after caller mutations.
     */
    std::vector<PathCommand> commands_;

    /**
     * @brief Transform used to build the last mesh, including its original device offset.
     */
    Affine placement_;

    /**
     * @brief Resolved fill convention stored with the retained mesh.
     */
    FillRule rule_ = FillRule::WINDING;

    /**
     * @brief Whether the retained geometry includes antialiased coverage.
     */
    bool smooth_ = false;

    /**
     * @brief Curve subdivision tolerance used for the retained mesh.
     */
    double tolerance_ = 0;
};

}

#endif
