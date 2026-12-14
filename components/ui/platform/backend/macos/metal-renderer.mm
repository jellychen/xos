/**
 * @file metal-renderer.mm
 * @brief Paints native AppKit frames directly into Metal display textures.
 */

#include "metal-renderer.h"

#include "appkit-window.h"
#if defined(XOS_UI_HAS_VIDEO)
#include "video/metal-video-importer.h"
#endif

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
#include "include/gpu/ganesh/mtl/GrMtlBackendSurface.h"
#include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"

#import <Metal/Metal.h>
#import <QuartzCore/CATransaction.h>
#import <dispatch/dispatch.h>

namespace XOS::UI::Detail {

/**
 * @brief Create the native layer and share its device and queue with Skia.
 * @param opaque True when Core Animation can composite the drawable as opaque.
 */
MetalRenderer::MetalRenderer(bool opaque) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    queue_ = [device newCommandQueue];
    if (!queue_) {
        return;
    }
    GrMtlBackendContext native;
    native.fDevice.retain((__bridge const void*)device);
    native.fQueue.retain((__bridge const void*)queue_);
    context_ = GrDirectContexts::MakeMetal(native);
    if (!context_) {
        return;
    }

#if defined(XOS_UI_HAS_NERION)
    nerion_ = std::make_unique<NerionHost>(*context_, Nerion::IsolatedOptions{
        .host_ = Nerion::HostGraphics::Metal((__bridge void*)queue_)});
#endif
#if defined(XOS_UI_HAS_VIDEO)
    video_ = std::make_unique<MetalVideoImporter>(*context_, device);
#endif
    layer_ = [CAMetalLayer layer];
    layer_.contentsGravity = kCAGravityTopLeft;
    layer_.device = device;
    layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer_.opaque = opaque;
    // Skia's backdrop filters sample the current drawable on the GPU. A render-only texture
    // cannot supply the pixels already drawn behind a translucent panel.
    layer_.framebufferOnly = NO;
    CGColorSpaceRef color = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (color) {
        layer_.colorspace = color;
        CGColorSpaceRelease(color);
    }
}

/**
 * @brief Let Skia retire its GPU resources even if detached views still retain tile images.
 */
MetalRenderer::~MetalRenderer() {
#if defined(XOS_UI_HAS_VIDEO)
    video_.reset();
#endif
#if defined(XOS_UI_HAS_NERION)
    nerion_.reset();
#endif
    [layer_ removeFromSuperlayer];
    if (context_) {
        context_->releaseResourcesAndAbandonContext();
    }
}

/**
 * @brief Report whether the native layer and Skia context can still draw.
 * @return True for a ready renderer.
 */
bool MetalRenderer::IsValid() const noexcept {
    return layer_ && context_ && !failed_;
}

/**
 * @brief Install Metal without taking ownership of the AppKit view's backing layer.
 * @param parent AppKit-owned layer hosting the drawing and native subviews.
 */
void MetalRenderer::Attach(CALayer* parent) {
    layer_.frame = parent.bounds;
    [parent insertSublayer:layer_ atIndex:0];
}

/**
 * @brief Cover the new content area before AppKit composites a resize.
 * @param metrics Current client geometry in physical pixels.
 * @param bounds Current AppKit content bounds in logical coordinates.
 */
void MetalRenderer::UpdateGeometry(WindowMetrics metrics, CGRect bounds) noexcept {
    if (metrics.pixel_width_ <= 0 || metrics.pixel_height_ <= 0) {
        return;
    }
    const auto size = CGSizeMake(metrics.pixel_width_, metrics.pixel_height_);
    if (!CGRectEqualToRect(layer_.frame, bounds) || layer_.contentsScale != metrics.scale_ ||
        !CGSizeEqualToSize(layer_.drawableSize, size)) {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        layer_.frame         = bounds;
        layer_.contentsScale = metrics.scale_;
        layer_.drawableSize  = size;
        [CATransaction commit];
    }
}

/**
 * @brief Acquire an attachment of the current backing dimensions for Ganesh.
 * @param metrics Current client geometry in physical pixels.
 * @param bounds Current AppKit content bounds in logical coordinates.
 * @return GPU surface wrapping the drawable, or empty when unavailable.
 */
sk_sp<SkSurface> MetalRenderer::Acquire(WindowMetrics metrics, CGRect bounds, bool synchronize) {
    if (!layer_.device) {
        Invalidate();
        return nullptr;
    }
    UpdateGeometry(metrics, bounds);
    if (layer_.presentsWithTransaction != synchronize) {
        layer_.presentsWithTransaction = synchronize;
    }
    auto drawable = [layer_ nextDrawable];
    if (!drawable) {
        return nullptr;
    }
    auto texture = drawable.texture;
    if (!texture) {
        Invalidate();
        return nullptr;
    }
    if (texture.width != static_cast<NSUInteger>(metrics.pixel_width_) ||
        texture.height != static_cast<NSUInteger>(metrics.pixel_height_)) {
        // The layer may still have a drawable left over from the previous size.
        return nullptr;
    }
    GrMtlTextureInfo native;
    native.fTexture.retain((__bridge const void*)texture);
    const auto target = GrBackendRenderTargets::MakeMtl(
        static_cast<int>(texture.width), static_cast<int>(texture.height), native);
    auto surface = SkSurfaces::WrapBackendRenderTarget(
        context_.get(), target, kTopLeft_GrSurfaceOrigin, kBGRA_8888_SkColorType,
        SkColorSpace::MakeSRGB(), nullptr);
    if (surface) {
        drawable_ = drawable;
    } else {
        Invalidate();
    }
    return surface;
}

/**
 * @brief Present a GPU frame after all of its Skia work on the same command queue.
 * @param surface Fully painted Skia GPU surface wrapping the acquired texture.
 * @param owner Weak window for main-thread recovery if the command fails.
 * @param initial Metrics of a drawable that can reveal the native window.
 * @return True when the drawable was submitted for presentation.
 */
bool MetalRenderer::Present(
    SkSurface&                   surface,
    std::weak_ptr<Window>        owner,
    std::optional<WindowMetrics> initial) {
    context_->flushAndSubmit(&surface);
    id<MTLCommandBuffer> commands = context_->abandoned() ? nil : [queue_ commandBuffer];
    if (!commands) {
        Invalidate();
        return false;
    }
    if (@available(macOS 10.15.4, *)) {
        if (initial) {
            const auto metrics = *initial;
            [drawable_ addPresentedHandler:^(id<MTLDrawable>) {
              dispatch_async(dispatch_get_main_queue(), ^{
                if (const auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
                    window->RevealFirstFrame(metrics);
                }
              });
            }];
            initial.reset();
        }
    }
    // A command-buffer presentation bypasses the current Core Animation transaction.
    dispatch_semaphore_t scheduled = nil;
    if (layer_.presentsWithTransaction) {
        scheduled = dispatch_semaphore_create(0);
        [commands addScheduledHandler:^(id<MTLCommandBuffer>) {
          dispatch_semaphore_signal(scheduled);
        }];
    } else {
        [commands presentDrawable:drawable_];
    }
    [commands addCompletedHandler:^(id<MTLCommandBuffer> submitted) {
      if (submitted.status == MTLCommandBufferStatusError) {
          dispatch_async(dispatch_get_main_queue(), ^{
            if (auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
                window->OnMetalSubmissionFailed();
            }
          });
      } else if (initial && submitted.status == MTLCommandBufferStatusCompleted) {
          dispatch_async(dispatch_get_main_queue(), ^{
            if (const auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
                window->RevealFirstFrame(*initial);
            }
          });
      }
    }];
    [commands commit];
    if (scheduled) {
        // Bound the main-thread scheduling wait to roughly one 120 Hz interval.
        // Never wait for GPU completion or present a timed-out frame later.
        if (dispatch_semaphore_wait(scheduled, dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_MSEC))) {
            return false;
        }
        [drawable_ present];
    }
    return true;
}

/**
 * @brief Release the frame's reference to the drawable without waiting for the GPU.
 */
void MetalRenderer::Finish() noexcept {
    drawable_ = nil;
}

/**
 * @brief Mark the renderer for retirement on the AppKit thread.
 */
void MetalRenderer::Invalidate() noexcept {
    failed_ = true;
}

}
