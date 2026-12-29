/**
 * @file metal-renderer.mm
 * @brief Paints native AppKit frames directly into Metal display textures.
 */

#include "metal-renderer.h"

#include <algorithm>
#include <cmath>

#include "appkit-window.h"
#include "appkit-shared-raster.h"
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
#import <IOSurface/IOSurface.h>
#import <QuartzCore/CATransaction.h>
#import <dispatch/dispatch.h>

namespace XOS::UI::Detail {

/**
 * @brief Create the native layer and share its device and queue with Skia.
 * @param opaque True when Core Animation can composite the drawable as opaque.
 */
MetalRenderer::MetalRenderer(bool opaque) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    queue_               = [device newCommandQueue];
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
    nerion_ = std::make_unique<NerionHost>(
        *context_,
        Nerion::IsolatedOptions{.host_ = Nerion::HostGraphics::Metal((__bridge void*)queue_)});
#endif
#if defined(XOS_UI_HAS_VIDEO)
    video_ = std::make_unique<MetalVideoImporter>(*context_, device);
#endif
    layer_                 = [CAMetalLayer layer];
    layer_.contentsGravity = kCAGravityTopLeft;
    layer_.device          = device;
    layer_.pixelFormat     = MTLPixelFormatBGRA8Unorm;
    layer_.opaque          = opaque;

    /*
     * Skia's backdrop filters sample the current drawable on the GPU. A render-only texture
     * cannot supply the pixels already drawn behind a translucent panel.
     */
    layer_.framebufferOnly = NO;
    CGColorSpaceRef color  = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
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
 * @brief One acquisition in flight. Only the UI thread updates pending_. The semaphore
 * publishes the drawable from the pool worker before the UI thread reads or clears it.
 */
struct MetalRenderer::DrawableRequest {
    /**
     * @brief Whether initialization has completed successfully.
     */
    dispatch_semaphore_t ready_ = dispatch_semaphore_create(0);

    /**
     * @brief Metal drawable associated with the pending presentation.
     */
    id<CAMetalDrawable> drawable_ = nil;

    /**
     * @brief Whether acquisition is still in progress.
     */
    bool pending_ = false;

    /**
     * @brief Whether the caller has stopped waiting for the drawable.
     */
    bool timed_out_ = false;
};

/**
 * @brief Request the next Metal drawable without blocking the input loop.
 */
void MetalRenderer::BeginDrawableRequest() noexcept {
    request_->pending_  = true;
    const auto    slot  = request_;
    CAMetalLayer* layer = layer_;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
      @autoreleasepool {
          slot->drawable_ = [layer nextDrawable];
          dispatch_semaphore_signal(slot->ready_);
      }
    });
}

/**
 * @brief Warm the drawable pool only when an animated window is leaving resize mode.
 */
void MetalRenderer::PrepareAnimatedDrawable() noexcept {
    /*
     * Only called when another display-paced paint is already requested. Overlap pool
     * acquisition with the current frame. A size change is checked by NextDrawable.
     */
    if (!request_ || request_->pending_) {
        return;
    }
    if (layer_.presentsWithTransaction != layer_.hidden) {
        layer_.presentsWithTransaction = layer_.hidden;
    }
    BeginDrawableRequest();
}

/**
 * @brief Bound AppKit's wait for a busy drawable pool.
 * @details A resize may hold a transaction that releases a previous drawable. Waiting
 * for nextDrawable on that same thread can stall input until the Metal timeout. The
 * worker retains only the layer and request, even when the window closes mid-acquire.
 * @param metrics Pixel dimensions expected by the current frame.
 * @return Available drawable or nil to let the native transaction complete first.
 */
id<CAMetalDrawable> MetalRenderer::NextDrawable(WindowMetrics metrics) {
    if (!request_) {
        /*
         * The first acquisition has no in-flight drawable and precedes window visibility.
         */
        request_ = std::make_shared<DrawableRequest>();
        return [layer_ nextDrawable];
    }

    /*
     * If the previous tick timed out, its result can already be the wrong size.
     * Discard it and permit one fresh request within the same UI time budget.
     */
    const bool retry = request_->pending_;
    const auto deadline =
        dispatch_time(DISPATCH_TIME_NOW, (request_->timed_out_ ? 4 : 3) * NSEC_PER_MSEC);
    for (unsigned attempt = 0; attempt < (retry ? 2u : 1u); ++attempt) {
        if (!request_->pending_) {
            BeginDrawableRequest();
        }
        if (dispatch_semaphore_wait(request_->ready_, deadline)) {
            request_->timed_out_ = true;
            return nil;
        }
        request_->timed_out_         = false;
        request_->pending_           = false;
        id<CAMetalDrawable> drawable = request_->drawable_;
        request_->drawable_          = nil;
        if (drawable && drawable.texture.width == static_cast<NSUInteger>(metrics.pixel_width_) &&
            drawable.texture.height == static_cast<NSUInteger>(metrics.pixel_height_)) {
            return drawable;
        }
    }
    return nil;
}

/**
 * @brief Back a size-changing frame with its own storage. Reconfiguring a visible
 * CAMetalLayer can invalidate the front drawable before its replacement is ready.
 * @param metrics Physical target dimensions.
 * @return A Metal render target whose storage Core Animation can retain.
 */
id<MTLTexture> MetalRenderer::ResizeTexture(WindowMetrics metrics) const {
    auto storage = CreateDisplaySurface(metrics.pixel_width_, metrics.pixel_height_, false);
    if (!storage) {
        return nil;
    }
    auto format        = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layer_.pixelFormat
                                                                     width:metrics.pixel_width_
                                                                    height:metrics.pixel_height_
                                                                 mipmapped:NO];
    format.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    format.storageMode = MTLStorageModeShared;
    auto texture       = [layer_.device newTextureWithDescriptor:format iosurface:storage plane:0];
    CFRelease(storage);
    return texture;
}

/**
 * @brief Pair completed GPU pixels and AppKit's new window frame in one transaction.
 * @param commands Fence queued after Skia's rendering commands on the same queue.
 * @return True when the compositor has taken ownership of the new frame.
 */
bool MetalRenderer::PresentResize(id<MTLCommandBuffer> commands) {
    const auto ready = dispatch_semaphore_create(0);
    [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
      dispatch_semaphore_signal(ready);
    }];
    [commands commit];

    /*
     * Space transitions are infrequent and cannot defer their geometry to the next display tick.
     */
    const auto budget = fullscreen_ ? 2 * schedule_budget_ms_ : 10;
    if (dispatch_semaphore_wait(ready, dispatch_time(DISPATCH_TIME_NOW, budget * NSEC_PER_MSEC))) {
        missed_resize_ = true;
        return false;
    }
    if (commands.status != MTLCommandBufferStatusCompleted) {
        Invalidate();
        return false;
    }
    missed_resize_ = false;
    auto parent    = layer_.superlayer;
    if (!parent || !resize_texture_.iosurface) {
        return false;
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    parent.contentsScale = layer_.contentsScale;
    parent.contents      = (__bridge id)resize_texture_.iosurface;
    layer_.hidden        = YES;
    [CATransaction commit];
    return true;
}

/**
 * @brief Acquire an attachment of the current backing dimensions for Ganesh.
 * @param metrics Current client geometry in physical pixels.
 * @param bounds Current AppKit content bounds in logical coordinates.
 * @param presentation Presentation.
 * @return GPU surface wrapping the drawable, or empty when unavailable.
 */
sk_sp<SkSurface>
MetalRenderer::Acquire(WindowMetrics metrics, CGRect bounds, Presentation presentation) {
    if (!layer_.device) {
        Invalidate();
        return nullptr;
    }
    UpdateGeometry(metrics, bounds);

    /*
     * Fullscreen changes can replace the onscreen drawable pool. Keep a completed
     * IOSurface on the parent through that transition. For other non-deferrable
     * changes, schedule a current-size drawable inside the AppKit transaction.
     */
    const bool synchronize = presentation != Presentation::ASYNC;
    fullscreen_            = presentation == Presentation::FULLSCREEN;
    schedule_budget_ms_ =
        fullscreen_ || presentation == Presentation::TRANSACTION
            ? static_cast<int>(std::clamp(1000.f / std::max(1.f, metrics.refresh_hz_), 8.f, 20.f))
            : 8;
    if (std::exchange(retain_recovery_, false) || fullscreen_ ||
        (presentation == Presentation::RETAINED && !missed_resize_)) {
        resize_texture_ = ResizeTexture(metrics);
    }
    const bool transactional = !resize_texture_ && (synchronize || layer_.hidden);
    if (!resize_texture_ && layer_.presentsWithTransaction != transactional) {
        layer_.presentsWithTransaction = transactional;
    }
    auto drawable = resize_texture_ ? nil : NextDrawable(metrics);
    if (!drawable && !resize_texture_ &&
        (synchronize || (request_ && request_->timed_out_ && !missed_resize_))) {
        /*
         * A held Core Animation transaction can exhaust the drawable pool. Keep
         * the worker's only outstanding request and use independent GPU storage
         * for this tick. Do not repeatedly wait if this path also misses its fence.
         */
        resize_texture_ = ResizeTexture(metrics);
    }
    auto texture = resize_texture_ ?: drawable.texture;
    if (!drawable && !resize_texture_) {
        verify_recovery_ = true;
        return nullptr;
    }
    if (!texture) {
        Invalidate();
        return nullptr;
    }
    if (texture.width != static_cast<NSUInteger>(metrics.pixel_width_) ||
        texture.height != static_cast<NSUInteger>(metrics.pixel_height_)) {
        /*
         * The layer may still have a drawable left over from the previous size.
         */
        return nullptr;
    }
    GrMtlTextureInfo native;
    native.fTexture.retain((__bridge const void*)texture);
    const auto target = GrBackendRenderTargets::MakeMtl(
        static_cast<int>(texture.width), static_cast<int>(texture.height), native);
    auto surface = SkSurfaces::WrapBackendRenderTarget(
        context_.get(),
        target,
        kTopLeft_GrSurfaceOrigin,
        kBGRA_8888_SkColorType,
        SkColorSpace::MakeSRGB(),
        nullptr);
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
    const auto serial = ++submission_;
    if (resize_texture_) {
        if (!PresentResize(commands)) {
            return false;
        }

        /*
         * A retained frame has no CAMetalDrawable presentation handler. Its pixels
         * become visible together with ApplyLiveFrame in the outer transaction.
         */
        if (initial) {
            const auto metrics = *initial;
            [CATransaction setCompletionBlock:^{
              if (auto window = std::static_pointer_cast<AppKitWindow>(owner.lock())) {
                  window->RevealFirstFrame(metrics);
              }
            }];
        }
        return true;
    }
    if (@available(macOS 10.15.4, *)) {
        if (std::exchange(verify_recovery_, false)) {
            /*
             * A drawable following pool starvation can itself be skipped. Publish
             * one completed texture instead of waiting indefinitely for this pool.
             */
            [drawable_ addPresentedHandler:^(id<MTLDrawable> frame) {
              if (frame.presentedTime > 0) {
                  return;
              }
              dispatch_async(dispatch_get_main_queue(), ^{
                if (auto window = std::static_pointer_cast<AppKitWindow>(owner.lock());
                    window && !window->IsClosed() && window->metal_ &&
                    window->first_frame_revealed_ && window->metal_->submission_ == serial) {
                    window->metal_->retain_recovery_ = true;
                    window->RequestFrame();
                }
              });
            }];
        }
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

    /*
     * A command-buffer presentation bypasses the current Core Animation transaction.
     */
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
        /*
         * Wait for scheduling only. A timed-out drawable can never appear later.
         */
        const auto deadline = dispatch_time(DISPATCH_TIME_NOW, schedule_budget_ms_ * NSEC_PER_MSEC);
        if (dispatch_semaphore_wait(scheduled, deadline)) {
            return false;
        }
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [drawable_ present];
        if (layer_.hidden) {
            layer_.hidden              = NO;
            layer_.superlayer.contents = nil;
        }
        [CATransaction commit];
    }
    missed_resize_ = false;
    return true;
}

/**
 * @brief Keep a temporary CPU image visible until the next matching Metal frame.
 */
void MetalRenderer::ShowRaster() noexcept {
    ++submission_;
    layer_.hidden = YES;
}

/**
 * @brief Release the frame's reference to the drawable without waiting for the GPU.
 */
void MetalRenderer::Finish() noexcept {
    drawable_       = nil;
    resize_texture_ = nil;
}

/**
 * @brief Mark the renderer for retirement on the AppKit thread.
 */
void MetalRenderer::Invalidate() noexcept {
    failed_ = true;
}

}
