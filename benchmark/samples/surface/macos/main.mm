/**
 * @file macos/main.mm
 * @brief Validate Layer-backed render presentation from a native AppKit window.
 */

#include "../desktop-lifecycle.h"
#include "../../../../components/nerion/platform/apple/surface.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>

#include <cmath>

namespace {

/**
 * @brief Scope one host-owned AppKit window and its presentation layer.
 */
class Window final {
public:

    /**
     * @brief Show one layer-backed content view that participates in WindowServer presentation.
     * @param width Initial client width in points.
     * @param height Initial client height in points.
     */
    Window(int width, int height) {
        const NSRect area          = NSMakeRect(112, 128, width, height);
        window_                    = [[NSWindow alloc]
            initWithContentRect:area
                      styleMask:NSWindowStyleMaskBorderless
                        backing:NSBackingStoreBuffered
                          defer:NO];
        window_.releasedWhenClosed = NO;
        window_.title              = @"Nerion Surface Smoke";
        window_.opaque             = NO;
        window_.backgroundColor    = NSColor.clearColor;
        window_.hasShadow          = NO;
        layer_                     = [CAMetalLayer layer];
        layer_.opaque              = NO;
        NSView* content            = window_.contentView;
        content.wantsLayer         = YES;
        content.layer              = layer_;
        [window_ orderFront:nil];
        Pump();
    }

    /**
     * @brief Close this native host after the renderer has released it.
     */
    ~Window() {
        [window_ close];
    }

    /**
     * @brief Dispatch AppKit events and commit layer geometry before the next present.
     */
    void Pump() const {
        @autoreleasepool {
            while (NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                       untilDate:[NSDate distantPast]
                                                          inMode:NSDefaultRunLoopMode
                                                         dequeue:YES]) {
                if (event.type == NSEventTypeKeyDown && event.keyCode == 53) {
                    [window_ orderOut:nil];
                } else {
                    [NSApp sendEvent:event];
                }
            }
            [window_.contentView layoutSubtreeIfNeeded];
            [CATransaction flush];
        }
    }

    /**
     * @brief Measure the native content in backing pixels.
     * @return Physical size and backing scale for NXR.
     */
    [[nodiscard]] std::pair<XOS::Nerion::PixelSize, float> Layout() const {
        NSView*    content = window_.contentView;
        const auto size    = [content convertRectToBacking:content.bounds].size;
        return {
            {static_cast<int>(std::lround(size.width)), static_cast<int>(std::lround(size.height))},
            static_cast<float>(window_.backingScaleFactor)
        };
    }

    /**
     * @brief Change the client geometry via AppKit.
     * @param width New width in points.
     * @param height New height in points.
     */
    void SetSize(int width, int height) const {
        [window_ setContentSize:NSMakeSize(width, height)];
    }

    /**
     * @brief Borrow a retained bridge to the content layer.
     * @return Platform Surface understood by all three macOS backends.
     */
    [[nodiscard]] XOS::Nerion::Surface PresentationSurface() const {
        return XOS::Nerion::AppleLayerSurface((__bridge void*)layer_).WithCompositorAlpha();
    }

    /**
     * @brief Compare post-presentation native drawable dimensions with the host layout.
     * @param size Expected framebuffer extent.
     * @param scale Expected pixels per point.
     */
    void VerifyLayout(XOS::Nerion::PixelSize size, float scale) const {
        const auto actual = layer_.drawableSize;
        if (window_.styleMask != NSWindowStyleMaskBorderless || window_.opaque ||
            window_.hasShadow || layer_.opaque ||
            !NSEqualSizes(window_.frame.size, window_.contentView.bounds.size)) {
            throw std::runtime_error("Expected a transparent, all-content AppKit window");
        }
        if (actual.width != size.width_ || actual.height != size.height_ ||
            layer_.contentsScale != scale) {
            throw std::runtime_error("CAMetalLayer extent or scale differs from the host");
        }
    }

    [[nodiscard]] bool ShouldClose() const { return !window_.visible; }

private:

    /**
     * @brief Hold native objects for each window generation.
     */
    NSWindow*     window_{};
    CAMetalLayer* layer_{};
};

}  // namespace

/**
 * @brief Initialize AppKit and run bounded native presentation checks on the UI thread.
 * @param argc Number of command-line arguments.
 * @param argv Backend and optional Skia selection.
 * @return One on a failed render check, or zero after both window generations complete.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        try {
            return XOS::Nerion::Benchmark::RunDesktopLifecycle<Window>(argc, argv, XOS::Nerion::Backend::METAL);
        } catch (const std::exception& error) {
            std::cerr << "NXR_SURFACE_SMOKE_FAILED " << error.what() << '\n';
            return 1;
        }
    }
}
