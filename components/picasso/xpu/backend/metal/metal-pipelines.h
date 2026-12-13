/**
 * @file metal-pipelines.h
 * @brief Compiled Metal stages shared by single-sample BGRA canvases.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_METAL_PIPELINES_H
#define XOS_PICASSO_XPU_BACKEND_METAL_METAL_PIPELINES_H

#import <Metal/Metal.h>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Immutable render and compute states after successful device compilation.
 * @details The compiler selects framebuffer fetch and SIMD features once per GPU.
 */
struct MetalPipelines {
    /**
     * @brief Compile the compute and single-sample fragment pipelines once per device.
     * @param library Borrowed library containing the shared vertex stage and effects.
     * @param format Color attachment format for both fragment pipelines.
     * @param fetch Whether the foreground shader composites against the current tile.
     * @throws std::runtime_error On pipeline creation failure.
     */
    void InitializeEffects(id<MTLLibrary> library, MTLPixelFormat format, bool fetch);

    /**
     * @brief Unblended strips for exact replacement of selected device pixels.
     */
    id<MTLRenderPipelineState> replace_ = nil;

    /**
     * @brief Apply source pixels or mask alpha inside the interpolated mesh.
     */
    id<MTLRenderPipelineState> sampled_ = nil;

    /**
     * @brief Analytic gradient, image, mask and programmable blending pipeline.
     */
    id<MTLRenderPipelineState> paint_ = nil;

    /**
     * @brief Replace the full attachment with the submitted source image.
     */
    id<MTLRenderPipelineState> upload_ = nil;

    /**
     * @brief Pipeline for compositing the reusable coverage mask.
     */
    id<MTLRenderPipelineState> cover_ = nil;

    /**
     * @brief Immutable source-over pipeline for deferred inline rectangles.
     */
    id<MTLRenderPipelineState> solid_ = nil;

    /**
     * @brief Convert a sampled single-sample attachment to tight native pixel rows.
     */
    id<MTLComputePipelineState> pack_ = nil;

    /**
     * @brief Reduce four premultiplied samples into one private packed pixel.
     */
    id<MTLRenderPipelineState> reduce_ = nil;

    /**
     * @brief Normalized Gaussian pass for both reduced axes.
     */
    id<MTLRenderPipelineState> level_ = nil;

    /**
     * @brief Short box cascade with a single rounding step after all three windows.
     */
    id<MTLRenderPipelineState> windows_ = nil;

    /**
     * @brief One pass of a wider odd-window cascade with a retained guard band.
     */
    id<MTLRenderPipelineState> box_ = nil;

#if defined(XOS_PICASSO_COVERAGE_CACHE)
    /**
     * @brief Optional horizontal rectangle rasterizer and vertical row expansion pipelines.
     */
    id<MTLComputePipelineState> bands_ = nil, columns_ = nil;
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
     * @brief One three-window tile per group of 128 threads.
     */
    id<MTLComputePipelineState> blur_ = nil;

    /**
     * @brief Optional single-SIMD strip shader for devices with 32-lane scans.
     */
    id<MTLComputePipelineState> strip_ = nil;

    /**
     * @brief Optional scalar shadow scan using one intermediate byte per sample.
     */
    id<MTLComputePipelineState> alpha_strip_ = nil;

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
     * @brief Optional source-over restore without matrix or artistic blend stages.
     */
    id<MTLRenderPipelineState> over_ = nil;

    /**
     * @brief Optional opaque geometry pipeline applying pointwise layer adjustments.
     */
    id<MTLRenderPipelineState> adjusted_ = nil;

    /**
     * @brief Source over a translated, filtered alpha plane.
     */
    id<MTLRenderPipelineState> shadow_ = nil;

    /**
     * @brief Unblended restoration with explicit background interpolation.
     */
    id<MTLRenderPipelineState> backdrop_ = nil;
};

}

#endif
