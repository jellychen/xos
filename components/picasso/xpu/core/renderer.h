/**
 * @file renderer.h
 * @brief Device-space solid geometry submission for the Picasso canvas.
 */

#ifndef XOS_PICASSO_XPU_CORE_RENDERER_H
#define XOS_PICASSO_XPU_CORE_RENDERER_H

#include "../backend/device.h"
#include "../../geometry/region.h"
#include "../../geometry/coverage-workspace.h"
#include "retained-mesh.h"
#include "../../geometry/affine.h"
#include "../../geometry/path-operation.h"

#include <array>
#include <optional>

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
     * @brief Check support for analytic source shading and destination reads.
     * @return True on a device with the programmable paint pipeline.
     */
    [[nodiscard]] bool SupportsPaint() const noexcept {
        return device_->SupportsPaint();
    }

    /**
     * @brief Check whether the device can blend a sampled source with geometric coverage.
     * @param operation Requested operator on premultiplied pixels.
     * @return True for programmable paints or the device compositor's operator range.
     */
    [[nodiscard]] bool SupportsBrush(BlendOperator operation) const noexcept {
        return SupportsPaint() || (GetBackend() != Backend::METAL && SupportsLayers() &&
                                   operation <= BlendOperator::HSL_LUMINOSITY);
    }

    /**
     * @brief Query whether the selected backend can sample isolated foregrounds.
     * @return True when an isolated attachment can be restored.
     */
    [[nodiscard]] bool SupportsLayers() const noexcept {
        return device_->SupportsLayers();
    }

    /**
     * @brief Check support for one resolved layer or image effect.
     * @param effects Filter plan borrowed through validation.
     * @return True when all stages can execute on this device.
     */
    [[nodiscard]] bool SupportsEffects(const LayerEffects& effects) const noexcept {
        return device_->SupportsEffects(effects);
    }

    /**
     * @brief Start a transparent layer on this queue, reusing a compatible child target.
     * @param width Positive width of the layer crop.
     * @param height Positive height of the layer crop.
     * @return Child owned until the next layer of a different size, or null if unsupported.
     * @throws std::runtime_error On resource or queue failure.
     * @throws std::bad_alloc On allocation failure.
     */
    [[nodiscard]] Renderer* BeginLayer(int width, int height);

    /**
     * @brief Make the completed attachment available to a later pass on the same queue.
     * @param source Parent source, borrowing this target and its strips through submission.
     * @throws std::runtime_error On command submission failure.
     */
    void BindLayer(PixelSource& source) {
        /*
         * An entire small pass fits Metal's inline vertex storage. Let the
         * parent encode it before the filter instead of committing twice.
         * Keep the stream intact until successful restore for retry safety.
         */
        source.attachment_ = device_.get();
        if (GetBackend() == Backend::METAL && clear_ && !region_pending_ && placements_.empty() &&
            bands_.size() <= 4096 / sizeof(Instance)) {
            source.initial_ = clear_;
            source.strips_  = bands_;
        } else {
            Flush();
        }
    }

    /**
     * @brief Discard all pending draws before a full replacement.
     * @param color Premultiplied ARGB.
     */
    void Clear(std::uint32_t color) noexcept {
        region_pending_ = false;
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
     * @param color Premultiplied source before opacity.
     * @param bounds Optional canvas clip for pixel-aligned coverage knots.
     * @param opacity Opacity to fold into the canvas coverage knots.
     * @param region Optional integer clip already in attachment coordinates.
     * @throws std::invalid_argument For invalid geometry.
     * @throws std::length_error For excessive subdivision.
     */
    void Draw(
        const Path&              path,
        const Affine&            placement,
        const Path*              clip,
        FillRule                 rule,
        bool                     smooth,
        double                   tolerance,
        std::uint32_t            color,
        std::optional<PixelRect> bounds  = std::nullopt,
        unsigned                 opacity = 255,
        const Region*            region  = nullptr);

    /**
     * @brief Append an axis-aligned fill without building a path.
     * @param rectangle Signed user-space rectangle.
     * @param transform Scale and translation.
     * @param smooth Whether to integrate fractional coverage.
     * @param color Premultiplied source before opacity.
     * @param opacity Opacity applied to the rectangle coverage.
     * @throws std::invalid_argument For invalid coordinates.
     */
    void DrawRect(
        Rect          rectangle,
        const Affine& transform,
        bool          smooth,
        std::uint32_t color,
        unsigned      opacity = 255);

    /**
     * @brief Emit disjoint pixel bands directly as paired triangles.
     * @param region Canonical integer rectangles.
     * @param dx Horizontal device displacement in pixels.
     * @param dy Vertical device displacement in pixels.
     * @param bounds Visible device bounds.
     * @param clip Additional complex mask in device coordinates.
     * @param color Premultiplied source pixel.
     * @param replace Overwrite covered pixels, including fully transparent ones.
     * @throws std::bad_alloc If the batch cannot grow.
     * @throws std::runtime_error On submission failure.
     */
    void DrawRegion(
        const Region& region,
        int           dx,
        int           dy,
        PixelRect     bounds,
        const Region* clip,
        std::uint32_t color,
        bool          replace);

    /**
     * @brief Submit a device-aligned image or mask with optional path coverage.
     * @param source Pixel values borrowed until submission completes on the host.
     * @param bounds Device rectangle for an unshaped draw.
     * @param shape Optional clipped outline in device coordinates.
     * @param rule Interior convention for the outline.
     * @param smooth Generate feather coverage for an outline.
     * @param tolerance Device flatness tolerance.
     * @param color Premultiplied tint, white for unchanged source pixels.
     * @param replace Upload an entire source image without reading old color.
     * @throws std::runtime_error On unsupported shading or submission failure.
     */
    void DrawSource(
        const PixelSource& source,
        PixelRect          bounds,
        const Path*        shape,
        FillRule           rule,
        bool               smooth,
        double             tolerance,
        std::uint32_t      color,
        bool               replace);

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
     * @brief Inspect a complete overwrite with no later geometry before a full image upload.
     * @return Pending premultiplied color, or no value when the target must be read.
     */
    [[nodiscard]] std::optional<std::uint32_t> PendingClear() const noexcept {
        if (region_pending_ || !placements_.empty() || !bands_.empty()) {
            return std::nullopt;
        }
        return clear_;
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
     * @brief Adopt a compatible offscreen device without rebuilding its pipelines.
     * @param device Exclusive attachment sharing its parent's queue.
     * @param width Positive target width.
     * @param height Positive target height.
     */
    Renderer(std::unique_ptr<Device> device, int width, int height);

    /**
     * @brief Apply an ordered source-space chain using two reusable device attachments.
     * @param image Initial pixels borrowed until the first upload completes.
     * @param steps Nonempty validated sequence in paint order.
     * @return Final device attachment borrowed until the next child draw.
     * @throws UnsupportedOperation If the current queue cannot execute a pass.
     * @throws std::runtime_error On resource creation or submission failure.
     */
    [[nodiscard]] Device* FilterImage(const Image& image, std::span<const LayerEffects> steps);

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
     * @brief Reuse one child target per depth and destroy it before the parent device.
     * @details Vulkan children borrow their ancestor's logical device and queue.
     */
    std::unique_ptr<Renderer> child_;

    /**
     * @brief Pending clear color or load the retained surface when absent.
     */
    std::optional<std::uint32_t> clear_{0};

    /**
     * @brief Ordered upload storage retained across frames.
     */
    std::vector<Instance> bands_;

    /**
     * @brief Bounded edge, coverage and span buffers reused by synchronous mesh generation.
     */
    Picasso::Detail::CoverageWorkspace workspace_;

    /**
     * @brief Immutable canonical bands retaining the identity of the last large region.
     */
    Region cached_region_;

    /**
     * @brief Device strips for one fully visible untransformed region, capped at 65536 runs.
     */
    std::vector<Instance> region_mesh_;

    /**
     * @brief The cached region is the sole pending draw after any attachment clear.
     */
    bool region_pending_ = false;

    /**
     * @brief Small working set of unclipped paths. Only the active slot owns pending placements.
     */
    std::array<RetainedMesh, 8> retained_;

    /**
     * @brief Slot whose triangles must be expanded before switching paths.
     */
    std::size_t active_ = 0;

    /**
     * @brief Round-robin replacement cursor, advanced only on cache misses.
     */
    std::size_t replacement_ = 0;

    /**
     * @brief Pending translations stored separately until a different primitive arrives.
     */
    std::vector<Placement> placements_;

    /**
     * @brief Materialize pending placements before changing the mesh or mixing draw types.
     * @throws std::length_error For an oversized vertex stream.
     */
    void ExpandPlacements();
};

}

#endif
