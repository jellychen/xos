/**
 * @file appkit-metal-recovery.mm
 * @brief Tests native Metal drawable retry and CPU fallback on the original AppKit view.
 */

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "include/core/SkCanvas.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/CAMetalLayer.h>
#import <objc/runtime.h>

namespace XOS::UI {
namespace {

/**
 * @brief Records one missed drawable and a later actual presentation from that same layer.
 */
struct DrawableProbe {
    /**
     * @brief Native layer used by the window under test.
     */
    CAMetalLayer* layer_;

    /**
     * @brief Whether the next drawable request for the test layer should return nil.
     */
    std::atomic<bool> miss_{true};

    /**
     * @brief Whether the fixture supplied the one-shot drawable miss.
     */
    std::atomic<bool> missed_{false};
    std::atomic<unsigned> acquired_{0};
    std::shared_ptr<std::atomic<unsigned>> callbacks_ = std::make_shared<std::atomic<unsigned>>(0);

    /**
     * @brief Completion marker retained by the Metal presentation callback.
     */
    std::shared_ptr<std::atomic<bool>> presented_ = std::make_shared<std::atomic<bool>>(false);
};

/**
 * @brief A pool worker can finish nextDrawable after the main thread has timed out.
 */
std::shared_ptr<DrawableProbe> activeProbe;

/**
 * @brief Saved implementation restored before the fixture releases its view.
 */
IMP nextDrawable;

/**
 * @brief Return a missing drawable once and watch for subsequent native presentation.
 * @param layer Native layer requesting its next drawable.
 * @param selector Original Objective-C selector.
 * @return Native drawable, or nil for the injected miss.
 */
id<CAMetalDrawable> ObserveNextDrawable(CAMetalLayer* layer, SEL selector) {
    const auto probe = std::atomic_load(&activeProbe);
    if (probe && layer == probe->layer_ && probe->miss_.exchange(false)) {
        probe->missed_ = true;
        return nil;
    }
    auto drawable = reinterpret_cast<id<CAMetalDrawable> (*)(CAMetalLayer*, SEL)>(nextDrawable)(
        layer, selector);
    if (probe && layer == probe->layer_ && probe->missed_) {
        ++probe->acquired_;
        const auto callbacks = probe->callbacks_;
        const auto presented = probe->presented_;
        [drawable addPresentedHandler:^(id<MTLDrawable> frame) {
          ++*callbacks;
          if (frame.presentedTime > 0) {
              presented->store(true);
          }
        }];
    }
    return drawable;
}

/**
 * @brief Locate the window's Metal layer in both the current and the comparison build.
 * @param backing AppKit content view's backing layer.
 * @return Native GPU layer, or nil when the window is using CPU drawing.
 */
CAMetalLayer* FindMetalLayer(CALayer* backing) {
    if ([backing isKindOfClass:CAMetalLayer.class]) {
        return static_cast<CAMetalLayer*>(backing);
    }
    for (CALayer* child in backing.sublayers) {
        if ([child isKindOfClass:CAMetalLayer.class]) {
            return static_cast<CAMetalLayer*>(child);
        }
    }
    return nil;
}

}

/**
 * @brief Check real GPU presentation after temporary starvation and CPU redraw after device loss.
 * @param app AppKit application hosting the test window.
 * @return True when both recovery paths preserve the window and native display timing.
 */
bool CheckAppKitMetalRecovery(Application& app) {
    using namespace std::chrono_literals;
    @autoreleasepool {
        auto window =
            app.OpenWindow({.title_ = "NXR Metal recovery", .width_ = 360, .height_ = 240});
        auto canvas = std::make_shared<CanvasView>();
        auto host   = ElementHost::Attach(window, canvas);
        if (!host) {
            return false;
        }
        NSWindow* native = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR Metal recovery"]) {
                native = candidate;
                break;
            }
        }
        auto* view    = native.contentView;
        auto* backing = view.layer;
        auto* metal   = FindMetalLayer(backing);
        if (!metal) {
            std::cerr << "Metal recovery requires an accelerated starting window\n";
            return false;
        }
        NSResponder* responder = native.firstResponder;
        NSView*      sentinel  = [[NSView alloc] initWithFrame:NSMakeRect(10, 12, 20, 18)];
        sentinel.wantsLayer    = YES;
        [view addSubview:sentinel];

        unsigned gpuFrames  = 0;
        unsigned cpuFrames  = 0;
        bool     pacedGpu   = false;
        bool     pacedCpu   = false;
        bool     noReadback = true;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            noReadback &= frame.gpu_readback_ == Window::Clock::duration::zero();
            if (frame.render_mode_ == RenderMode::GPU) {
                ++gpuFrames;
                pacedGpu |= frame.display_paced_;
            } else {
                ++cpuFrames;
                pacedCpu |= frame.display_paced_;
            }
        });
        canvas->SetDrawHandler([](SkCanvas& output, const SkRect&) { output.clear(SK_ColorBLUE); });
        const auto pumpUntil = [&](const auto& ready) {
            const auto deadline = Window::Clock::now() + 2s;
            while (!ready() && Window::Clock::now() < deadline && app.Pump(15ms)) {
            }
            return ready();
        };
        window->SetVSyncEnabled(false);
        const bool started = pumpUntil([&] { return gpuFrames != 0 && native.alphaValue == 1; });

        const auto state = std::make_shared<DrawableProbe>();
        state->layer_ = metal;
        const auto    method = class_getInstanceMethod(metal.class, @selector(nextDrawable));
        nextDrawable         = method_getImplementation(method);
        std::atomic_store(&activeProbe, state);
        method_setImplementation(method, reinterpret_cast<IMP>(ObserveNextDrawable));
        window->RequestFrame();
        // If the compositor skips the recovery drawable (zero presentedTime), require
        // a completed, native-size Metal IOSurface in the actual presentation layer.
        // Only the test inspects a pixel. Production rendering never maps this texture.
        const auto retainedFrame = [&] {
            if (!metal.hidden || cpuFrames || !state->callbacks_->load()) return false;
            CALayer* visible = backing.presentationLayer;
            const auto frame = (__bridge IOSurfaceRef)visible.contents;
            const auto size = [view convertSizeToBacking:view.bounds.size];
            if (!frame || CFGetTypeID(frame) != IOSurfaceGetTypeID() ||
                IOSurfaceGetWidth(frame) != std::lround(size.width) ||
                IOSurfaceGetHeight(frame) != std::lround(size.height) ||
                IOSurfaceLock(frame, kIOSurfaceLockReadOnly, nullptr) != KERN_SUCCESS) return false;
            const auto* px = static_cast<const unsigned char*>(IOSurfaceGetBaseAddress(frame));
            const bool blue = px && px[0] == 255 && !px[1] && !px[2] && px[3] == 255;
            IOSurfaceUnlock(frame, kIOSurfaceLockReadOnly, nullptr);
            return blue;
        };
        const bool recovered = started && pumpUntil([&] {
            return state->missed_ && pacedGpu && (state->presented_->load() || retainedFrame());
        });
        if (recovered && !state->presented_->load()) {
            std::cout << "Verified retained Metal pixels after skipped drawable\n";
        }
        method_setImplementation(method, nextDrawable);
        std::atomic_store(&activeProbe, std::shared_ptr<DrawableProbe>{});

        // Removing the layer's native device has the same recovery requirement as device loss.
        metal.device                 = nil;
        const auto gpuBeforeFallback = gpuFrames;
        window->RequestFrame();
        const bool drewRaster = pumpUntil([&] { return cpuFrames != 0; });
        bool       tick       = false;
        const bool resumed    = drewRaster && window->RequestVSync([&](auto) { tick = true; }) &&
                             pumpUntil([&] { return tick && pacedCpu; });
        const auto backingSize = [view convertSizeToBacking:view.bounds.size];
        const auto image       = (__bridge CGImageRef)backing.contents;
        const bool preserved   = native.contentView == view && view.layer == backing &&
                               native.firstResponder == responder && sentinel.superview == view &&
                               !FindMetalLayer(backing) && image &&
                               CGImageGetWidth(image) == std::lround(backingSize.width) &&
                               CGImageGetHeight(image) == std::lround(backingSize.height);
        window->SetFrameSubmissionCallback({});
        window->Close();
        if (!recovered || !resumed || !preserved) {
            std::cerr << "Metal recovery: initially visible=" << started
                      << " visible=" << bool(native.occlusionState & NSWindowOcclusionStateVisible)
                      << " acquired=" << state->acquired_ << " callbacks=" << *state->callbacks_
                      << " missed=" << state->missed_ << " paced=" << pacedGpu
                      << " presented=" << state->presented_->load() << " raster=" << drewRaster
                      << " native CPU=" << resumed << " view preserved=" << preserved << '\n';
        }
        return recovered && resumed && preserved && gpuFrames == gpuBeforeFallback && noReadback;
    }
}

}
