/**
 * @file appkit-resize.mm
 * @brief Verifies layout, presentation and timers while AppKit tracks window geometry.
 */

#include "ui/backend/application.h"
#include "ui/backend/platform/macos/appkit-raster-renderer.h"
#include "ui/backend/platform/macos/appkit-shared-raster.h"
#include "ui/backend/platform/macos/borderless-window.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPixmap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <string_view>
#include <thread>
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
 * @param expectedType Optional native image type, or zero to accept either CPU path.
 * @return True if layout and the backing image match the requested size in tracking mode.
 */
bool WaitForTrackingFrame(NSView* view, const Element& child, NSSize size, CFTypeID expectedType = 0) {
    const auto mode    = (__bridge CFStringRef)NSEventTrackingRunLoopMode;
    const auto backing = [view convertSizeToBacking:size];
    const auto width   = static_cast<std::size_t>(std::lround(backing.width));
    const auto height  = static_cast<std::size_t>(std::lround(backing.height));
    const auto end     = CFAbsoluteTimeGetCurrent() + 0.5;
    for (auto remaining = end - CFAbsoluteTimeGetCurrent(); remaining > 0;
         remaining      = end - CFAbsoluteTimeGetCurrent()) {
        CFRunLoopRunInMode(mode, remaining, true);
        const auto bounds = child.GetBounds();
        const id contents = view.layer.contents;
        if (!contents || bounds.width() != size.width / 2 || bounds.height() != size.height) {
            continue;
        }
        const auto type = CFGetTypeID((__bridge CFTypeRef)contents);
        if (expectedType && type != expectedType) {
            continue;
        }
        if (type == IOSurfaceGetTypeID()) {
            const auto image = (__bridge IOSurfaceRef)contents;
            if (IOSurfaceGetWidth(image) == width && IOSurfaceGetHeight(image) == height) {
                return true;
            }
        } else if (type == CGImageGetTypeID() &&
                   CGImageGetWidth((__bridge CGImageRef)contents) == width &&
                   CGImageGetHeight((__bridge CGImageRef)contents) == height) {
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
    renderer->ReleaseCachedBuffers();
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
    const WindowMetrics        metrics{1960, 1340, 2, 60};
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

    if (renderer.Acquire({800, 600, 1, 60}, true) || renderer.Acquire(metrics, true) ||
        !paint(SK_ColorRED)) {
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
 * @brief Switch the real window between shared and bitmap frames without changing old pixels.
 * @param native AppKit window using the CPU renderer.
 * @param child Canvas occupying half the window and providing an identifiable first pixel.
 * @return True when both paths present correct sizes and retain the previous image.
 */
bool CheckSharedResizeRoundTrip(NSWindow* native, Element& child) {
    auto* view = native.contentView;
    const auto report = [&](const char* phase) {
        std::cerr << "AppKit " << phase << " size=" << NSStringFromSize(view.bounds.size).UTF8String
                  << " scale=" << native.backingScaleFactor
                  << " visible=" << bool(native.occlusionState & NSWindowOcclusionStateVisible)
                  << " layer=" << (view.layer.contents ? [view.layer.contents className].UTF8String : "empty")
                  << '\n';
        return false;
    };
    // A 1x display may clamp a 1340-point-tall client to the visible screen.
    // Trade height for width to keep the same >8 MiB, <16 MiB backing-store test.
    const auto visible = [view convertSizeToBacking:native.screen.visibleFrame.size];
    const auto height = std::clamp(std::floor(visible.height - 96), 480., 1340.);
    const auto width = 2 * std::ceil((1960. * 1340.) / (2 * height));
    const auto sharedSize = [view convertSizeFromBacking:NSMakeSize(width, height)];
    child.SetBackground(SK_ColorCYAN);
    [native setContentSize:sharedSize];
    if (!WaitForTrackingFrame(view, child, sharedSize)) {
        return report("grow");
    }
    child.SetBackground(SK_ColorRED);
    if (!WaitForTrackingFrame(view, child, sharedSize, IOSurfaceGetTypeID())) {
        return report("shared first");
    }
    const id retained = view.layer.contents;
    if (ReadSharedPixel(retained) != SK_ColorRED) {
        return report("red pixels");
    }

    const auto smallSize = NSMakeSize(376, 268);
    child.SetBackground(SK_ColorBLUE);
    [native setContentSize:smallSize];
    if (!WaitForTrackingFrame(view, child, smallSize)) {
        return report("shrink");
    }
    const id bitmap = view.layer.contents;
    if (CFGetTypeID((__bridge CFTypeRef)bitmap) != CGImageGetTypeID() ||
        ReadFirstPixel((__bridge CGImageRef)bitmap) != SK_ColorBLUE) {
        return report("blue pixels");
    }

    child.SetBackground(SK_ColorCYAN);
    [native setContentSize:sharedSize];
    if (!WaitForTrackingFrame(view, child, sharedSize)) {
        return report("regrow");
    }
    child.SetBackground(SK_ColorGREEN);
    const bool valid = WaitForTrackingFrame(view, child, sharedSize, IOSurfaceGetTypeID()) &&
           ReadSharedPixel(view.layer.contents) == SK_ColorGREEN &&
           ReadSharedPixel(retained) == SK_ColorRED &&
           ReadFirstPixel((__bridge CGImageRef)bitmap) == SK_ColorBLUE;
    return valid || report("retained pixels");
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
 * @brief Resize a real NSWindow and receive worker tasks in tracking mode.
 * @param app Application driving the AppKit backend under test.
 * @return True when tracking mode delivers resize frames, a UI timer and a Common task.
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

        const auto ui = app.GetTaskRunner();
        Common::TaskTicket task;
        bool taskFired = false;
        bool trackingMode = false;
        std::thread producer([&] {
            task = ui.TryPostCancelable(Common::SequencedTaskRunner::Task([&] {
                const auto mode = CFRunLoopCopyCurrentMode(CFRunLoopGetCurrent());
                taskFired = ui.RunsTasksInCurrentSequence();
                trackingMode = mode &&
                               CFEqual(mode, (__bridge CFStringRef)NSEventTrackingRunLoopMode);
                if (mode) {
                    CFRelease(mode);
                }
            }));
        });
        producer.join();
        if (task && !taskFired) {
            // Enter tracking immediately after the worker posts. AppKit geometry calls can
            // otherwise service default-mode sources before the tracking test starts.
            CFRunLoopRunInMode((__bridge CFStringRef)NSEventTrackingRunLoopMode, 0.2, false);
        }
        const bool trackingTask = task && taskFired && trackingMode;
        task.Cancel();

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
        const bool shared     = superseded && CheckSharedResizeRoundTrip(native, *child);
        window->Close();
        if (!(host && grew && shrank && retained && timerFired && trackingTask && paced &&
              superseded && shared)) {
            std::cerr << "AppKit tracking: task accepted=" << static_cast<bool>(task)
                      << ", ran on UI=" << taskFired << ", tracking mode=" << trackingMode
                      << ", timer=" << timerFired << ", grew=" << grew << ", shrank=" << shrank
                      << ", retained=" << retained << ", paced=" << paced
                      << ", superseded=" << superseded << ", shared=" << shared << '\n';
        }
        return host && grew && shrank && retained && timerFired && trackingTask && paced &&
               superseded && shared;
    }
}

/**
 * @brief Verify painting and native layer coverage after maximizing and restoring a window.
 * @param app Application driving AppKit events.
 * @param mode Requested CPU or Metal renderer.
 * @return True if the drawable and the painted pixels cover the client area at each size.
 */
bool CheckAppKitMaximizedFrame(Application& app, RenderMode mode) {
    using namespace std::chrono_literals;
    const auto* title = mode == RenderMode::CPU ? "NXR CPU maximize" : "NXR Metal maximize";
    auto window = app.OpenWindow(
        {.title_ = title, .width_ = 320, .height_ = 240, .render_mode_ = mode});
    if (!window) {
        return false;
    }
    NSWindow* native = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if (std::string_view(candidate.title.UTF8String ?: "") == title) {
            native = candidate;
            break;
        }
    }
    auto canvas = std::make_shared<CanvasView>();
    if (!native || !canvas->SetAttribute("width", "100%") ||
        !canvas->SetAttribute("height", "100%")) {
        window->Close();
        return false;
    }
    SkISize painted{};
    canvas->SetDrawHandler([&](SkCanvas& target, const SkRect& bounds) {
        const auto device = target.imageInfo().dimensions();
        const auto clip   = target.getDeviceClipBounds();
        constexpr std::array kColors{SK_ColorRED, SK_ColorGREEN, SK_ColorBLUE, SK_ColorYELLOW};
        const auto halfWidth  = bounds.width() * .5f;
        const auto halfHeight = bounds.height() * .5f;
        for (std::size_t index = 0; index < kColors.size(); ++index) {
            SkPaint paint;
            paint.setColor(kColors[index]);
            target.drawRect(
                SkRect::MakeXYWH(
                    index % 2 * halfWidth, index / 2 * halfHeight, halfWidth, halfHeight),
                paint);
        }
        // Check the full clip in both modes and inspect the readable CPU backing.
        bool       complete  = clip == SkIRect::MakeSize(device);
        const auto pixelInfo = SkImageInfo::Make(1, 1, kBGRA_8888_SkColorType, kOpaque_SkAlphaType);
        for (std::size_t index = 0;
             mode == RenderMode::CPU && complete && index < kColors.size(); ++index) {
            SkColor    pixel = SK_ColorTRANSPARENT;
            const auto x     = device.width() * (index % 2 == 0 ? 1 : 3) / 4;
            const auto y     = device.height() * (index / 2 == 0 ? 1 : 3) / 4;
            complete = target.readPixels(pixelInfo, &pixel, sizeof(pixel), x, y) &&
                       pixel == kColors[index];
        }
        painted = complete ? device : SkISize{};
    });
    auto host = ElementHost::Attach(window, canvas);
    SkISize submitted{};
    bool maximizeAfterFrame = false;
    bool requestedFromFrame = false;
    bool zoomedInsideFrame  = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.render_mode_ == mode) {
            submitted = SkISize::Make(frame.metrics_.pixel_width_, frame.metrics_.pixel_height_);
        }
        if (std::exchange(maximizeAfterFrame, false)) {
            requestedFromFrame = window->Maximize();
            zoomedInsideFrame  = native.zoomed;
        }
    });
    const auto metalLayer = [&]() -> CAMetalLayer* {
        for (CALayer* layer in native.contentView.layer.sublayers) {
            if ([layer isKindOfClass:CAMetalLayer.class]) {
                return static_cast<CAMetalLayer*>(layer);
            }
        }
        return nil;
    };
    const auto layerCoversClient = [&] {
        auto* layer = metalLayer();
        if (mode == RenderMode::CPU) {
            return native.contentView.layerContentsPlacement == NSViewLayerContentsPlacementTopLeft;
        }
        return layer && [layer.contentsGravity isEqualToString:kCAGravityTopLeft] &&
               CGRectEqualToRect(layer.frame, native.contentView.bounds);
    };
    const auto waitForFrame = [&] {
        const auto deadline = Window::Clock::now() + 2s;
        do {
            auto*      view    = native.contentView;
            const auto backing = [view convertRectToBacking:view.bounds].size;
            const auto size =
                SkISize::Make(std::lround(backing.width), std::lround(backing.height));
            if (!size.isEmpty() && size == painted && size == submitted) {
                if (mode == RenderMode::CPU) {
                    return true;
                }
                auto* layer = metalLayer();
                if (layer && CGSizeEqualToSize(layer.drawableSize, backing) &&
                    layerCoversClient()) {
                    return true;
                }
            }
        } while (Window::Clock::now() < deadline && app.Pump(16ms));
        std::cerr << "AppKit maximize drawable " << submitted.width() << 'x' << submitted.height()
                  << ", painted " << painted.width() << 'x' << painted.height() << '\n';
        if (mode == RenderMode::GPU) {
            auto*     layer = metalLayer();
            NSString* frame = layer ? NSStringFromRect(layer.frame) : @"missing";
            std::cerr << "Metal layer " << frame.UTF8String
                      << ", drawable " << NSStringFromSize(layer.drawableSize).UTF8String
                      << ", view " << NSStringFromRect(native.contentView.bounds).UTF8String
                      << '\n';
        }
        return false;
    };
    const bool initial = host && waitForFrame();
    // Reverse direction before pumping. Old content must stay anchored throughout
    // the burst and the next settled frame must match the last requested size.
    bool coversAfterResize = true;
    bool resized = initial;
    for (int step = 0; step < 6 && resized; ++step) {
        const int offset = (5 - step) * 20;
        for (auto size : {NSMakeSize(710 - offset, 460), NSMakeSize(390, 290 + offset),
                          NSMakeSize(640 - offset, 420 - offset)}) {
            [native setContentSize:size];
            coversAfterResize &= layerCoversClient();
        }
        resized = coversAfterResize && waitForFrame();
    }
    // Drive the native delegate and frame setter as one tracking burst. Neither
    // intermediate boundary may be visible before the matching pixels arrive.
    if (resized) {
        const auto before = native.frame;
        auto target = before;
        auto* center = NSNotificationCenter.defaultCenter;
        const auto beginResize = [&](NSEventType type, NSInteger clicks) {
            auto* event = [NSEvent mouseEventWithType:type
                                            location:NSMakePoint(10, 10)
                                       modifierFlags:0
                                           timestamp:0
                                        windowNumber:native.windowNumber
                                             context:nil
                                         eventNumber:0
                                          clickCount:clicks
                                            pressure:1];
            [(id<NXRResizeDelegate>)native.delegate nxrBeginLiveResizeWithEvent:event];
        };
        // AppKit must be able to apply each intermediate zoom frame immediately.
        beginResize(NSEventTypeLeftMouseDown, 2);
        target.size.width += 110;
        __block int intermediate = 0;
        id observer = [center addObserverForName:NSWindowDidResizeNotification
                                         object:native
                                          queue:nil
                                     usingBlock:^(NSNotification* note) {
            NSWindow* window = note.object;
            if (window.frame.size.width > before.size.width &&
                window.frame.size.width < target.size.width) {
                ++intermediate;
            }
        }];
        [native setFrame:target display:YES animate:YES];
        [center removeObserver:observer];
        std::cout << "AppKit animated resize intermediate sizes: " << intermediate << '\n';
        const auto verifyFrame = [&](const char* phase, NSRect expected) {
            if (NSEqualRects(native.frame, expected)) return true;
            std::cerr << "AppKit " << phase << " expected " << NSStringFromRect(expected).UTF8String
                      << " got " << NSStringFromRect(native.frame).UTF8String << '\n';
            return false;
        };
        resized = verifyFrame("animated zoom", target);
        [native setFrame:before display:YES];
        resized = resized && verifyFrame("zoom restore", before);
        [center postNotificationName:NSWindowDidEndLiveResizeNotification object:native];
        beginResize(NSEventTypeLeftMouseDragged, 1);
        target = before;
        target.size.width += 42;
        [native setFrame:target display:YES];
        target.size.width -= 87;
        target.origin.x += 45;
        target.size.height -= 30;
        [native setFrame:target display:YES];
        resized = resized && verifyFrame("hold pending drag", before);
        submitted = {};
        resized = resized && waitForFrame() && verifyFrame("commit latest drag", target);
        // Release the mouse before the last target gets a normal render turn.
        target.size.height += 22;
        [native setFrame:target display:YES animate:NO];
        resized = resized && verifyFrame("hold final drag", NSMakeRect(target.origin.x, target.origin.y,
            target.size.width, target.size.height - 22));
        [center postNotificationName:NSWindowDidEndLiveResizeNotification object:native];
        resized = resized && verifyFrame("release final drag", target) && waitForFrame();
    }
    const auto restoredSize = submitted;
    const bool maximized = resized && window->Maximize() && native.zoomed && layerCoversClient() &&
                           waitForFrame() &&
                           submitted.width() > restoredSize.width() &&
                           submitted.height() > restoredSize.height();
    const bool restored = maximized && window->Restore() && !native.zoomed && layerCoversClient() &&
                          waitForFrame() && submitted == restoredSize;
    if (restored) {
        maximizeAfterFrame = true;
        window->RequestFrame();
        const auto deadline = Window::Clock::now() + 2s;
        while (!native.zoomed && Window::Clock::now() < deadline && app.Pump(16ms)) {
        }
    }
    const bool deferred = requestedFromFrame && !zoomedInsideFrame && native.zoomed &&
                          layerCoversClient() && waitForFrame();
    window->SetFrameSubmissionCallback({});
    window->Close();
    if (!restored || !deferred) {
        std::cerr << "AppKit maximize coverage mode " << static_cast<int>(mode) << ": initial="
                  << initial << ", resized=" << resized << ", maximized=" << maximized
                  << ", restored=" << restored << ", deferred=" << deferred
                  << ", immediate layer coverage="
                  << coversAfterResize << '\n';
    }
    return restored && deferred;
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
