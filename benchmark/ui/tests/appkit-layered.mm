/**
 * @file appkit-layered.mm
 * @brief Verifies the startup renderer preference and transparent native frames on AppKit.
 */

#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <chrono>
#include <cmath>
#include <iostream>

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

namespace XOS::UI {
namespace {

/**
 * @brief Check that the bitmap contains a clear corner and a premultiplied red region.
 * @param contents Native backing layer contents from the CPU presentation.
 * @return True if the provider preserved both zero and partial alpha.
 */
bool HasAlphaPixels(id contents) {
    const auto image = (__bridge CGImageRef)contents;
    if (!image || CFGetTypeID(image) != CGImageGetTypeID() ||
        CGImageGetAlphaInfo(image) != kCGImageAlphaPremultipliedFirst) {
        return false;
    }
    const auto data = CGDataProviderCopyData(CGImageGetDataProvider(image));
    if (!data) {
        return false;
    }
    // Sample within the painted rectangle at the top-left, regardless of display scale.
    const auto offset = CGImageGetBytesPerRow(image) * 25 + 25 * 4;
    const auto pixels = CFDataGetBytePtr(data);
    const bool alpha  = static_cast<std::size_t>(CFDataGetLength(data)) >= offset + 4 &&
                       pixels[3] == 0 && pixels[offset + 2] == 128 && pixels[offset + 3] == 128;
    CFRelease(data);
    return alpha;
}

/**
 * @brief Exercise the initial frame and a client resize with the same native composition path.
 * @param app AppKit test application.
 * @param options Creation settings of the window under test.
 * @param expected Renderer required for each submitted frame.
 * @return True when both frame submissions used the selected renderer and preserved alpha.
 */
bool CheckLayeredFrames(Application& app, const WindowOptions& options, RenderMode expected) {
    using namespace std::chrono_literals;
    auto window = app.OpenWindow(options);
    auto view   = std::make_shared<CanvasView>();
    auto host   = ElementHost::Attach(window, view);
    if (!host) {
        return false;
    }
    view->SetDrawHandler([](SkCanvas& canvas, const SkRect&) {
        SkPaint paint;
        paint.setColor(SkColorSetARGB(128, 255, 0, 0));
        canvas.drawRect(SkRect::MakeLTRB(8, 8, 40, 40), paint);
    });
    NSWindow* native = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if (options.title_ == candidate.title.UTF8String) {
            native = candidate;
            break;
        }
    }
    const auto backing = native.contentView.layer;
    if (!backing || native.alphaValue != 0 || native.opaque ||
        native.backgroundColor.alphaComponent != 0 || backing.opaque ||
        (native.styleMask & NSWindowStyleMaskTitled)) {
        return false;
    }
    FrameSubmission frame;
    unsigned        submissions = 0;
    bool            correctMode = true;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& submitted) {
        frame = submitted;
        ++submissions;
        correctMode &= submitted.render_mode_ == expected &&
                       submitted.gpu_readback_ == Window::Clock::duration::zero();
    });
    const auto waitForSize = [&](int width, int height) {
        const auto ready = [&] {
            const auto& metrics = frame.metrics_;
            return submissions && metrics.pixel_width_ == std::lround(width * metrics.scale_) &&
                   metrics.pixel_height_ == std::lround(height * metrics.scale_);
        };
        const auto deadline = Window::Clock::now() + 2s;
        while (!ready() && Window::Clock::now() < deadline && app.Pump(15ms)) {
        }
        return ready();
    };
    const auto hasAlpha = [&] {
        if (expected == RenderMode::CPU) {
            return HasAlphaPixels(backing.contents);
        }
        for (CALayer* child in backing.sublayers) {
            if ([child isKindOfClass:CAMetalLayer.class]) {
                const auto size = static_cast<CAMetalLayer*>(child).drawableSize;
                return !child.opaque && size.width == frame.metrics_.pixel_width_ &&
                       size.height == frame.metrics_.pixel_height_;
            }
        }
        return false;
    };

    const bool firstSubmission = waitForSize(options.width_, options.height_) && hasAlpha();
    const auto revealDeadline  = Window::Clock::now() + 2s;
    while (native.alphaValue == 0 && Window::Clock::now() < revealDeadline && app.Pump(15ms)) {
    }
    const bool initial = firstSubmission && native.alphaValue == 1;
    [native setContentSize:NSMakeSize(240, 160)];
    const bool resized = waitForSize(240, 160) && hasAlpha();
    window->SetFrameSubmissionCallback({});
    window->Close();
    if (!initial || !resized || !correctMode) {
        std::cerr << options.title_ << ": initial=" << initial << ", resized=" << resized
                  << ", first submission=" << firstSubmission << ", alpha=" << native.alphaValue
                  << ", selected renderer=" << correctMode << ", submissions=" << submissions
                  << '\n';
    }
    return initial && resized && correctMode;
}

}

/**
 * @brief Exercise an explicitly CPU-rendered window and verify that the next window defaults to
 * GPU.
 * @param app AppKit test application.
 * @return True when both transparent windows use their requested rendering path.
 */
bool CheckAppKitLayeredRenderers(Application& app) {
    @autoreleasepool {
        return CheckLayeredFrames(
                   app,
                   {.title_       = "NXR transparent CPU",
                    .width_       = 180,
                    .height_      = 120,
                    .layered_     = true,
                    .render_mode_ = RenderMode::CPU},
                   RenderMode::CPU) &&
               CheckLayeredFrames(
                   app,
                   {.title_   = "NXR transparent Metal",
                    .width_   = 180,
                    .height_  = 120,
                    .layered_ = true},
                   RenderMode::GPU);
    }
}

}
