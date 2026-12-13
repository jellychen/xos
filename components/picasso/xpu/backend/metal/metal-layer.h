/**
 * @file metal-layer.h
 * @brief Ordered filtering and composition of isolated Metal layers.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_METAL_LAYER_H
#define XOS_PICASSO_XPU_BACKEND_METAL_METAL_LAYER_H

#include "../../core/gaussian-weights.h"
#include "../../core/pixel-source.h"

#include <array>

#import <Metal/Metal.h>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Encodes layers on one serial queue, with ARC-owned tracked scratch buffers.
 * @details Call Prepare before opening the render pass, then Bind on that pass.
 * The command buffer retains every resource it consumes until completion.
 */
class MetalLayer {
public:

    /**
     * @brief Compile the compute and single-sample fragment pipelines once per device.
     * @param library Borrowed library containing the shared vertex stage and effects.
     * @param format Color attachment format for both fragment pipelines.
     * @param fetch Whether the foreground shader composites against the current tile.
     * @param solid Pipeline shared with inline geometry on the parent device.
     * @throws std::runtime_error On pipeline creation failure.
     */
    void Initialize(
        id<MTLLibrary>             library,
        MTLPixelFormat             format,
        bool                       fetch,
        id<MTLRenderPipelineState> solid);

    /**
     * @brief Encode ordered image filters on packed input before sampling the draw.
     * @param command Pending command retaining every intermediate until completion.
     * @param source Image dimensions and validated sequence borrowed during encoding.
     * @param pixels Fenced upload slot with one packed word per pixel.
     * @return Filtered packed samples for this render pass.
     * @throws std::runtime_error If intermediate allocation or encoding fails.
     */
    [[nodiscard]] id<MTLBuffer>
    ProcessImage(id<MTLCommandBuffer> command, const PixelSource& source, id<MTLBuffer> pixels);

    /**
     * @brief Encode foreground and background filtering before the parent pass.
     * @param command Pending command on the device queue.
     * @param target Parent attachment containing all earlier draws.
     * @param source Layer crop and effect settings borrowed for this submission.
     * @param pixels Fenced foreground upload, writable by a second axis.
     * @param child Private attachment with optional inline geometry, or nil for an image.
     * @return Packed foreground, or nil when sampling the child texture directly.
     * @throws std::runtime_error If allocation or encoding fails.
     */
    [[nodiscard]] id<MTLBuffer> Prepare(
        id<MTLCommandBuffer> command,
        id<MTLTexture>       target,
        const PixelSource&   source,
        id<MTLBuffer>        pixels,
        id<MTLTexture>       child);

    /**
     * @brief Select source-over or complete backdrop replacement.
     * @param encoder Active parent pass immediately following Prepare.
     * @param effects Borrowed settings used by Prepare.
     * @param direct Sample the child texture directly for a pointwise operation.
     */
    void Bind(id<MTLRenderCommandEncoder> encoder, const LayerEffects& effects, bool direct)
        const noexcept;

private:

    /**
     * @brief Render the last child batch inside its parent's command buffer.
     * @param command Parent command receiving the pass before any layer filters.
     * @param source Complete pass with an initial clear and optional inline strips.
     * @param child Private attachment for the complete inline pass.
     * @throws std::runtime_error On encoder creation failure.
     */
    void DrawChild(id<MTLCommandBuffer> command, const PixelSource& source, id<MTLTexture> child)
        const;

    /**
     * @brief Immutable source-over pipeline for deferred inline rectangles.
     */
    id<MTLRenderPipelineState> solid_ = nil;

    /**
     * @brief Pack the previous child pass into private BGRA storage for filtering.
     * @param command Parent pass command buffer.
     * @param texture Input attachment, already submitted on this queue.
     * @param region Signed origin and dimensions, zero for the entire attachment.
     * @return Private buffer valid until the next capture on this queue.
     * @throws std::runtime_error On allocation or encoding failure.
     */
    [[nodiscard]] id<MTLBuffer>
    Capture(id<MTLCommandBuffer> command, id<MTLTexture> texture, std::array<int, 4> region = {});

    /**
     * @brief Convert a sampled single-sample attachment to tight native pixel rows.
     */
    id<MTLComputePipelineState> pack_ = nil;

    /**
     * @brief Tracked private input reused across successive offscreen passes.
     */
    id<MTLBuffer> captured_ = nil;

    /**
     * @brief Run each nonempty axis with an encoder boundary between dependent writes.
     * @param command Parent command retaining the private working buffers.
     * @param source Input including any row padding.
     * @param destination Output using the same pitch, disjoint for one-axis filters.
     * @param size Visible dimensions in pixels.
     * @param pitch Physical row stride in pixels.
     * @param kernel Matched windows and edge extension rule.
     * @param shift Optional integral shadow offsets in source pixels.
     * @param texture Optional first-axis input attachment with a tightly packed logical plane.
     * @param origin Signed attachment coordinate of the first logical pixel.
     * @throws std::runtime_error If a working buffer or encoder is unavailable.
     */
    void Filter(
        id<MTLCommandBuffer>              command,
        id<MTLBuffer>                     source,
        id<MTLBuffer>                     destination,
        MTLSize                           size,
        NSUInteger                        pitch,
        const Picasso::Detail::BoxKernel& kernel,
        std::array<int, 2>                shift   = {},
        id<MTLTexture>                    texture = nil,
        std::array<int, 2>                origin  = {});

#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /**
     * @brief Reuse a completed transparent layer after an exact integer translation.
     * @param command Parent command retaining the new pass on a miss.
     * @param source Complete inline rectangle stream and filter settings.
     * @param child Private attachment populated on a cache miss.
     * @return Unmodulated filtered plane, or nil when caching is inapplicable.
     * @throws std::runtime_error On filter or texture conversion failure.
     */
    [[nodiscard]] id<MTLBuffer>
    FilterRectangles(id<MTLCommandBuffer> command, const PixelSource& source, id<MTLTexture> child);

    /**
     * @brief Exactly normalized pixel bounds, colors and coverage in painter order.
     */
    std::vector<Instance> rectangles_;

    /**
     * @brief Tracked filtered plane and producer that must complete before reuse.
     */
    id<MTLBuffer>        rectangle_pixels_  = nil;
    id<MTLCommandBuffer> rectangle_command_ = nil;

    /**
     * @brief Exact convolution selection and retained dimensions including the entire halo.
     */
    Picasso::Detail::BoxKernel rectangle_kernel_{};
    int                        rectangle_width_ = 0, rectangle_height_ = 0;

    /**
     * @brief Reuse a translated layer only after comparing every source byte.
     * @param command Command borrowing the filtered result until GPU completion.
     * @param source Original source, placement and isolated layer operations.
     * @param kernel Nonidentity transparent-edge blur with bounded support.
     * @return Private filtered plane, or nil to use the ordinary filter path.
     * @throws std::runtime_error If encoding a new blur fails.
     */
    [[nodiscard]] id<MTLBuffer> FilterTranslated(
        id<MTLCommandBuffer>              command,
        const PixelSource&                source,
        const Picasso::Detail::BoxKernel& kernel);

    /**
     * @brief Read-only packed input including the complete transparent filter support.
     */
    id<MTLBuffer> cached_input_ = nil;

    /**
     * @brief Unmodulated result before color, opacity, clipping or parent composition.
     */
    id<MTLBuffer> cached_output_ = nil;

    /**
     * @brief Producer of the retained result, checked before reusing either plane.
     */
    id<MTLCommandBuffer> producer_ = nil;

    /**
     * @brief Horizontal and vertical windows belonging to the retained pixel pair.
     */
    Picasso::Detail::BoxKernel cached_kernel_{};

    /**
     * @brief Width and height of the retained planes, including the full halo in pixels.
     */
    int cached_width_ = 0, cached_height_ = 0;

    /**
     * @brief Device origin and dimensions of an active translated result, zero otherwise.
     */
    std::array<int, 4> placement_{};
#endif

    /**
     * @brief Direct discrete convolution for exact quality and sub-two-pixel sigmas.
     */
    id<MTLComputePipelineState> gaussian_ = nil;

    /**
     * @brief Quantize one color operation or prepare and composite a shadow mask.
     */
    id<MTLComputePipelineState> image_ = nil;

    /**
     * @brief Packed symmetric coefficients for direct discrete convolution.
     */
    GaussianWeights weights_;

    /**
     * @brief One three-window tile per group of 128 threads.
     */
    id<MTLComputePipelineState> blur_ = nil;

    /**
     * @brief Optional single-SIMD strip shader for devices with 32-lane scans.
     */
    id<MTLComputePipelineState> strip_ = nil;

    /**
     * @brief Optional first-axis pipeline reading directly from a private attachment.
     */
    id<MTLComputePipelineState> texture_strip_ = nil;

    /**
     * @brief Source-over foreground with color and opacity adjustment.
     */
    id<MTLRenderPipelineState> layer_ = nil;

    /**
     * @brief Pointwise layer restore sampling the child color texture in place.
     */
    id<MTLRenderPipelineState> direct_ = nil;

    /**
     * @brief Source over a translated, filtered alpha plane.
     */
    id<MTLRenderPipelineState> shadow_ = nil;

    /**
     * @brief Unblended restoration with explicit background interpolation.
     */
    id<MTLRenderPipelineState> backdrop_ = nil;

    /**
     * @brief Tracked GPU-only intermediate shared by consecutive separable passes.
     */
    id<MTLBuffer> scratch_ = nil;

    /**
     * @brief Separate destination when only one foreground axis is enabled.
     */
    id<MTLBuffer> foreground_ = nil;

    /**
     * @brief Original parent crop including the convolution halo and row padding.
     */
    id<MTLBuffer> original_ = nil;

    /**
     * @brief Filtered parent with the same layout as the original capture.
     */
    id<MTLBuffer> filtered_ = nil;

    /**
     * @brief Whether the current child consists solely of a transparent clear.
     */
    bool empty_foreground_ = false;

    /**
     * @brief Column of the layer origin within the current capture.
     */
    int x_ = 0;

    /**
     * @brief Row of the layer origin within the current capture.
     */
    int y_ = 0;

    /**
     * @brief Capture row stride in pixels, aligned to a Metal blit boundary.
     */
    int pitch_ = 0;
};

}

#endif
