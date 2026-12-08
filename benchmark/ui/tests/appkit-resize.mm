/**
 * @file appkit-resize.mm
 * @brief Verifies layout, presentation and timers while AppKit tracks window geometry.
 */

#include "ui/platform/application.h"
#include "ui/platform/backend/macos/appkit-raster-renderer.h"
#include "ui/platform/backend/macos/appkit-shared-raster.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/canvas-view.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPixmap.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <type_traits>
#include <utility>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

namespace XOS::UI {
namespace {

/**
 * @brief Drive only the AppKit tracking mode until the requested geometry is painted.
 * @param view Native drawing view whose layer stores the Skia image.
 * @param child Yoga child sized at half the window width and the entire height.
 * @param size Expected client size in points.
 * @return True if layout and the backing image match the requested size in tracking mode.
 */
bool WaitForTrackingFrame(NSView* view, const Element& child, NSSize size) {
    const auto mode    = (__bridge CFStringRef)NSEventTrackingRunLoopMode;
    const auto backing = [view convertSizeToBacking:size];
    const auto width   = static_cast<std::size_t>(std::lround(backing.width));
    const auto height  = static_cast<std::size_t>(std::lround(backing.height));
    const auto end     = CFAbsoluteTimeGetCurrent() + 0.5;
    for (auto remaining = end - CFAbsoluteTimeGetCurrent(); remaining > 0;
         remaining      = end - CFAbsoluteTimeGetCurrent()) {
        CFRunLoopRunInMode(mode, remaining, true);
        const auto bounds   = child.GetBounds();
        const auto contents = (__bridge CGImageRef)view.layer.contents;
        if (contents && CGImageGetWidth(contents) == width &&
            CGImageGetHeight(contents) == height && bounds.width() == size.width / 2 &&
            bounds.height() == size.height) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Read the RGB channels of the first pixel in a native BGRA backing image.
 * @param image Retained Core Animation backing image.
 * @return Pixel with an opaque alpha channel, or transparent if no pixel is available.
 */
SkColor ReadFirstPixel(CGImageRef image) {
    if (!image || CGImageGetBitsPerPixel(image) != 32) {
        return SK_ColorTRANSPARENT;
    }
    const auto data = CGDataProviderCopyData(CGImageGetDataProvider(image));
    if (!data) {
        return SK_ColorTRANSPARENT;
    }
    const auto* bytes = CFDataGetBytePtr(data);
    const auto  color = CFDataGetLength(data) >= 4 ? SkColorSetRGB(bytes[2], bytes[1], bytes[0])
                                                   : SK_ColorTRANSPARENT;
    CFRelease(data);
    return color;
}

/**
 * @brief Prove that a native reader keeps its pixels and released storage survives a resize.
 * @return True when reuse preserves live images, including one above the pool limit.
 */
bool CheckRasterReuse() {
    auto renderer = std::make_unique<Detail::AppKitRasterRenderer>();
    using Image   = std::unique_ptr<std::remove_pointer_t<CGImageRef>, decltype(&CGImageRelease)>;
    const auto paint = [&](int width, int height, SkColor color) -> std::pair<Image, const void*> {
        const auto surface = renderer->Acquire({width, height, 1, 60}, true);
        if (!surface) {
            return {Image(nullptr, CGImageRelease), nullptr};
        }
        surface->getCanvas()->clear(color);
        SkPixmap pixels;
        if (!surface->peekPixels(&pixels)) {
            renderer->Finish();
            return {Image(nullptr, CGImageRelease), nullptr};
        }
        Image image(renderer->MakeImage(pixels), CGImageRelease);
        renderer->Finish();
        return {std::move(image), pixels.addr()};
    };

    auto [first, firstPixels]         = paint(800, 600, SK_ColorRED);
    const auto [second, secondPixels] = paint(808, 600, SK_ColorBLUE);
    if (!first || !second || firstPixels == secondPixels ||
        ReadFirstPixel(first.get()) != SK_ColorRED) {
        return false;
    }
    first.reset();
    const auto [third, thirdPixels] = paint(816, 600, SK_ColorGREEN);
    // Keep the first large frame alive while recycling the second.
    const auto [large, largePixels] = paint(4096, 2064, SK_ColorYELLOW);
    auto [spare, sparePixels]       = paint(4096, 2064, SK_ColorBLUE);
    if (!large || !spare || largePixels == sparePixels) {
        return false;
    }
    spare.reset();
    const auto [reused, reusedPixels]     = paint(4096, 2064, SK_ColorGREEN);
    const auto [restored, restoredPixels] = paint(800, 600, SK_ColorCYAN);
    renderer.reset();
    return third && thirdPixels == firstPixels && ReadFirstPixel(second.get()) == SK_ColorBLUE &&
           ReadFirstPixel(third.get()) == SK_ColorGREEN && reused && restored &&
           reusedPixels == sparePixels && largePixels != restoredPixels &&
           CGImageGetWidth(large.get()) == 4096 && CGImageGetHeight(large.get()) == 2064 &&
           ReadFirstPixel(large.get()) == SK_ColorYELLOW &&
           ReadFirstPixel(restored.get()) == SK_ColorCYAN;
}

/**
 * @brief Read one pixel from a shared native layer image under a CPU read lock.
 * @param contents Layer contents published by the shared renderer.
 * @return Packed BGRA channels as stored, or transparent when no shared image is available.
 */
SkColor ReadSharedPixel(id contents) {
    const auto image = (__bridge IOSurfaceRef)contents;
    if (!image || CFGetTypeID(image) != IOSurfaceGetTypeID() ||
        IOSurfaceLock(image, kIOSurfaceLockReadOnly, nullptr) != KERN_SUCCESS) {
        return SK_ColorTRANSPARENT;
    }
    const auto* bytes = static_cast<const std::uint8_t*>(IOSurfaceGetBaseAddress(image));
    const auto color = bytes ? SkColorSetARGB(bytes[3], bytes[2], bytes[1], bytes[0])
                             : SK_ColorTRANSPARENT;
    IOSurfaceUnlock(image, kIOSurfaceLockReadOnly, nullptr);
    return color;
}

/**
 * @brief Check independent storage and exact BGRA pixels after native publication.
 * @return True when replacing and aborting shared frames leaves published pixels intact.
 */
bool CheckSharedRaster() {
    Detail::AppKitSharedRaster renderer;
    const WindowMetrics        metrics{3200, 1800, 2, 60};
    CALayer*                   layer = [CALayer layer];
    const auto                 paint = [&](SkColor color, bool opaque = true) {
        const auto surface = renderer.Acquire(metrics, opaque);
        if (!surface) {
            return false;
        }
        surface->getCanvas()->clear(color);
        SkPixmap   pixels;
        const auto image = surface->peekPixels(&pixels) ? renderer.Publish(pixels) : nullptr;
        layer.contents = (__bridge id)image;
        renderer.Finish();
        return image && IOSurfaceGetWidth(image) == metrics.pixel_width_ &&
               IOSurfaceGetHeight(image) == metrics.pixel_height_;
    };

    if (renderer.Acquire({800, 600, 1, 60}, true) || !paint(SK_ColorRED)) {
        return false;
    }
    const id first = layer.contents;
    {
        const auto abandoned = renderer.Acquire(metrics, true);
        if (!abandoned) {
            return false;
        }
        abandoned->getCanvas()->clear(SK_ColorGREEN);
    }
    renderer.Finish();
    return paint(SK_ColorBLUE) && layer.contents != first &&
           ReadSharedPixel(first) == SK_ColorRED && ReadSharedPixel(layer.contents) == SK_ColorBLUE &&
           paint(SkColorSetARGB(128, 255, 0, 0), false) &&
           ReadSharedPixel(layer.contents) == SkColorSetARGB(128, 128, 0, 0);
}

/**
 * @brief Verify the shared raster's native ownership and Skia pixel lease independently.
 * @return True when only acknowledged and fully released surfaces are recycled.
 */
bool CheckSharedRasterReuse() {
    Detail::AppKitSharedRaster renderer;
    const WindowMetrics        metrics{2304, 1840, 2, 60};
    const auto paint = [&](SkColor color) -> std::pair<sk_sp<SkSurface>, IOSurfaceRef> {
        auto surface = renderer.Acquire(metrics, true);
        if (!surface) {
            return {};
        }
        surface->getCanvas()->clear(color);
        SkPixmap   pixels;
        const auto image = surface->peekPixels(&pixels) ? renderer.Publish(pixels) : nullptr;
        return {std::move(surface), image};
    };
    const auto releaseReader = [](IOSurfaceRef image) {
        IOSurfaceDecrementUseCount(image);
        CFRelease(image);
    };
    const auto retainReader = [&](IOSurfaceRef image) {
        CFRetain(image);
        IOSurfaceIncrementUseCount(image);
        return std::unique_ptr<std::remove_pointer_t<IOSurfaceRef>, decltype(releaseReader)>(
            image, releaseReader);
    };

    auto [firstSurface, first] = paint(SK_ColorRED);
    if (!first) {
        return false;
    }
    const id firstIdentity = (__bridge id)first;
    auto     firstReader   = retainReader(first);
    renderer.ObservePresentation();
    firstSurface.reset();
    renderer.Finish();

    auto [secondSurface, second] = paint(SK_ColorBLUE);
    if (!second || second == first) {
        return false;
    }
    const id secondIdentity = (__bridge id)second;
    auto     secondReader   = retainReader(second);
    renderer.ObservePresentation();
    secondReader.reset();
    secondSurface.reset();
    renderer.Finish();

    // The first frame still has a reader and the second remains installed on the layer.
    auto [thirdSurface, third] = paint(SK_ColorGREEN);
    if (!third || third == first || third == second ||
        ReadSharedPixel((__bridge id)first) != SK_ColorRED ||
        ReadSharedPixel((__bridge id)second) != SK_ColorBLUE) {
        return false;
    }
    // Retain the identity without registering a reader, like a handoff with no native use yet.
    const id unacknowledged = (__bridge id)third;
    renderer.ObservePresentation();
    thirdSurface.reset();
    renderer.Finish();

    firstReader.reset();
    auto [fourthSurface, fourth] = paint(SK_ColorCYAN);
    if (!fourth || (__bridge id)fourth != firstIdentity) {
        return false;
    }
    const auto fourthReader = retainReader(fourth);
    renderer.ObservePresentation();
    fourthSurface.reset();
    renderer.Finish();

    auto [retainedSurface, retained] = paint(SK_ColorYELLOW);
    if (!retained || (__bridge id)retained != secondIdentity) {
        return false;
    }
    auto retainedReader = retainReader(retained);
    renderer.ObservePresentation();
    retainedReader.reset();
    renderer.Finish();

    auto [currentSurface, current] = paint(SK_ColorMAGENTA);
    if (!current || current == fourth || current == retained ||
        (__bridge id)current == unacknowledged) {
        return false;
    }
    const auto currentReader = retainReader(current);
    renderer.ObservePresentation();
    currentSurface.reset();
    renderer.Finish();

    // The yellow frame now has neither a native reader nor the layer, only its Skia wrapper.
    auto [probeSurface, probe] = paint(SK_ColorRED);
    if (!probe || probe == retained || (__bridge id)probe == unacknowledged ||
        ReadSharedPixel((__bridge id)retained) != SK_ColorYELLOW) {
        return false;
    }
    probeSurface.reset();
    renderer.Finish();
    retainedSurface.reset();

    const auto [recycledSurface, recycled] = paint(SK_ColorGREEN);
    return (__bridge id)recycled == secondIdentity &&
           ReadSharedPixel((__bridge id)recycled) == SK_ColorGREEN;
}

/**
 * @brief Repaint repeatedly at the same size while a prior raster remains retained.
 * @param app Application driving the native event pump.
 * @param view Drawing view with a red frame already published.
 * @param child Element whose visible color changes in the next frame.
 * @return True when each new image and the retained original have the expected colors.
 */
bool CheckRetainedRaster(Application& app, NSView* view, Element& child) {
    using namespace std::chrono_literals;
    const id oldContents = view.layer.contents;
    if (ReadFirstPixel((__bridge CGImageRef)oldContents) != SK_ColorRED) {
        return false;
    }
    for (auto color :
         {SK_ColorBLUE, SK_ColorGREEN, SK_ColorYELLOW, SK_ColorMAGENTA, SK_ColorCYAN}) {
        const id previous = view.layer.contents;
        child.SetBackground(color);
        const auto deadline = Window::Clock::now() + 1s;
        while (view.layer.contents == previous && Window::Clock::now() < deadline &&
               app.Pump(20ms)) {
        }
        if (ReadFirstPixel((__bridge CGImageRef)view.layer.contents) != color ||
            ReadFirstPixel((__bridge CGImageRef)oldContents) != SK_ColorRED) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Verify that a resize requested in a display callback submits in that frame.
 * @param app Application driving the native event pump.
 * @param window Window exposing native frame timing.
 * @param native AppKit window whose content size will change.
 * @param child Yoga child sized at half the window width and the entire height.
 * @return True if the new layout was submitted on the same display tick.
 */
bool CheckDisplayPacedResize(Application& app, Window& window, NSWindow* native, Element& child) {
    using namespace std::chrono_literals;
    const auto requested = NSMakeSize(482, 330);
    const auto backing   = [native.contentView convertSizeToBacking:requested];
    bool       submitted = false;
    bool       correct   = false;
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.metrics_.pixel_width_ == std::lround(backing.width) &&
            frame.metrics_.pixel_height_ == std::lround(backing.height)) {
            const auto bounds = child.GetBounds();
            submitted = true;
            correct = frame.display_paced_ && bounds.width() == requested.width / 2 &&
                      bounds.height() == requested.height;
        }
    });
    const auto requestedTick = window.RequestVSync([native, requested](Window::Clock::time_point) {
        [native setContentSize:requested];
    });
    const auto deadline = Window::Clock::now() + 1s;
    while (requestedTick && !submitted && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    window.SetFrameSubmissionCallback({});
    return submitted && correct;
}

/**
 * @brief Change geometry during drawing and ensure the superseded frame is discarded.
 * @param app Application driving the native event pump.
 * @param window Window exposing native frame timing.
 * @param native AppKit window whose content size will change.
 * @param child Canvas with a callback that resizes the window on its next draw.
 * @return True if the first submitted frame matches the new geometry.
 */
bool CheckResizeDuringDraw(Application& app, Window& window, NSWindow* native, CanvasView& child) {
    using namespace std::chrono_literals;
    const auto requested = NSMakeSize(420, 296);
    const auto backing   = [native.contentView convertSizeToBacking:requested];
    bool       resized   = false;
    bool       submitted = false;
    bool       correct   = false;
    child.SetDrawHandler([&](SkCanvas&, const SkRect&) {
        if (!resized) {
            resized = true;
            [native setContentSize:requested];
        }
    });
    window.SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (resized && !submitted) {
            submitted = true;
            correct   = frame.metrics_.pixel_width_ == std::lround(backing.width) &&
                      frame.metrics_.pixel_height_ == std::lround(backing.height) &&
                      child.GetBounds().width() == requested.width / 2 &&
                      child.GetBounds().height() == requested.height;
        }
    });
    const auto deadline = Window::Clock::now() + 1s;
    while (!submitted && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    window.SetFrameSubmissionCallback({});
    child.SetDrawHandler({});
    return submitted && correct;
}

}

/**
 * @brief Resize a real NSWindow and wait for work in the tracking mode alone.
 * @param app Application driving the AppKit backend under test.
 * @return True when consecutive resizes and a UI timer run without entering Application::Pump.
 */
bool CheckAppKitLiveResize(Application& app) {
    @autoreleasepool {
        if (!CheckRasterReuse() || !CheckSharedRaster() || !CheckSharedRasterReuse()) {
            return false;
        }
        auto window = app.OpenWindow({
            .title_ = "NXR UI resize check", .width_ = 320, .height_ = 240,
            .render_mode_ = RenderMode::CPU});
        if (!window) {
            return false;
        }
        NSWindow* native = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR UI resize check"]) {
                native = candidate;
                break;
            }
        }
        if (!native) {
            window->Close();
            return false;
        }

        auto root  = std::make_shared<ElementGroup>();
        auto child = std::make_shared<CanvasView>();
        child->SetBackground(SK_ColorRED);
        if (!root->SetAttribute("width", "100%") || !root->SetAttribute("height", "100%") ||
            !child->SetAttribute("width", "50%") || !child->SetAttribute("height", "100%") ||
            !root->AddChild(child)) {
            window->Close();
            return false;
        }
        auto       host       = ElementHost::Attach(window, root);
        bool       timerFired = false;
        const auto timer =
            app.StartTimer(std::chrono::milliseconds(10), false, [&] { timerFired = true; });

        const auto larger  = NSMakeSize(516, 364);
        const auto smaller = NSMakeSize(376, 268);
        [native setContentSize:larger];
        const bool grew     = WaitForTrackingFrame(native.contentView, *child, larger);
        const bool retained = grew && CheckRetainedRaster(app, native.contentView, *child);
        [native setContentSize:smaller];
        const bool shrank = WaitForTrackingFrame(native.contentView, *child, smaller);
        if (!timerFired) {
            CFRunLoopRunInMode((__bridge CFStringRef)NSEventTrackingRunLoopMode, 0.2, false);
        }
        app.CancelTimer(timer);
        const bool paced      = shrank && CheckDisplayPacedResize(app, *window, native, *child);
        const bool superseded = paced && CheckResizeDuringDraw(app, *window, native, *child);
        window->Close();
        return host && grew && shrank && retained && timerFired && paced && superseded;
    }
}

/**
 * @brief Verify Metal frame pacing while the window is non-key and during key-window transfers.
 * @param app Application whose native loop will deliver the display ticks.
 * @return True when the tested states consistently use the display clock and Metal renderer.
 */
bool CheckAppKitNonKeyDisplayClock(Application& app) {
    using namespace std::chrono_literals;
    auto background = app.OpenWindow(
        {.title_       = "NXR non-key display check",
         .width_       = 384,
         .height_      = 256,
         .render_mode_ = RenderMode::GPU});
    auto foreground = app.OpenWindow(
        {.title_       = "NXR key display check",
         .width_       = 176,
         .height_      = 120,
         .render_mode_ = RenderMode::CPU});
    if (!background || !foreground) {
        return false;
    }

    NSWindow* native = nil;
    NSWindow* peer   = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if ([candidate.title isEqualToString:@"NXR non-key display check"]) {
            native = candidate;
        } else if ([candidate.title isEqualToString:@"NXR key display check"]) {
            peer = candidate;
        }
    }
    const auto host = ElementHost::Attach(background, std::make_shared<ElementGroup>());
    const auto wait = [&](const auto& predicate) {
        const auto timeout = Window::Clock::now() + 2s;
        while (!predicate() && Window::Clock::now() < timeout && app.Pump(20ms)) {
        }
        return predicate();
    };
    const auto nonKey = [&] { return native && native.visible && !native.keyWindow; };
    // The smaller front window leaves part of the test window visible at the same center.
    static_cast<void>(foreground->BringToTop());
    bool                         passed      = host && peer && wait(nonKey);
    int                          ticks       = 0;
    int                          frames      = 0;
    bool                         validFrames = true;
    std::optional<std::uint64_t> lastTarget;
    background->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        // Ignore startup drawing until a requested native tick has reached the client.
        if (frame.display_paced_ && frames < ticks) {
            const auto& tick = frame.display_tick_;
            validFrames      = validFrames && frame.render_mode_ == RenderMode::GPU && tick &&
                          tick->requested_ <= tick->received_ &&
                          tick->received_ <= frame.draw_started_;
            if (@available(macOS 14, *)) {
                const auto target = tick ? tick->native_time_us_ : std::nullopt;
                validFrames       = validFrames && tick && !tick->posted_ && target &&
                              (!lastTarget || *lastTarget < *target);
                lastTarget = target;
            }
            ++frames;
        }
    });
    const auto requestFrame = [&] {
        const auto expected = frames + 1;
        return background->RequestVSync([&](Window::Clock::time_point) { ++ticks; }) &&
               wait([&] { return ticks == expected && frames == expected; }) && validFrames;
    };
    passed = passed && requestFrame() && nonKey() && requestFrame() && nonKey();
    if (passed && NSApp.active) {
        [native makeKeyAndOrderFront:nil];
        passed = wait([&] { return native.keyWindow; }) && requestFrame();
        if (passed) {
            const auto expected = frames + 1;
            passed = background->RequestVSync([&](Window::Clock::time_point) { ++ticks; });
            [peer makeKeyAndOrderFront:nil];
            passed = passed && wait([&] { return ticks == expected && frames == expected; }) &&
                     nonKey() && validFrames;
        }
        if (passed) {
            std::cout << "AppKit Metal clock held through key-window transfers\n";
        }
    }
    background->SetFrameSubmissionCallback({});
    foreground->Close();
    background->Close();
    return passed && validFrames;
}
}
