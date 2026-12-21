/** Verify the actual AppKit fullscreen transition with the same glass and vector scene as the demo. */
#include "boards.h"
#include "ui/backend/application.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>
#import <IOSurface/IOSurface.h>

#include <chrono>
#include <cstdio>

namespace XOS::UI::Sample {
namespace {
bool Covers(NSView* view, SkISize expected) {
    if (!view || expected.isEmpty()) return false;
    auto* layer = view.layer;
    for (CALayer* child in layer.sublayers) {
        if (!child.hidden && [child isKindOfClass:CAMetalLayer.class]) {
            auto* gpu = static_cast<CAMetalLayer*>(child);
            return CGRectEqualToRect(gpu.frame, view.bounds) &&
                   CGSizeEqualToSize(gpu.drawableSize, CGSizeMake(expected.width(), expected.height()));
        }
    }
    const auto contents = (__bridge CFTypeRef)layer.contents;
    if (!contents) return false;
    if (CFGetTypeID(contents) == IOSurfaceGetTypeID()) {
        const auto surface = (__bridge IOSurfaceRef)layer.contents;
        return IOSurfaceGetWidth(surface) == expected.width() &&
               IOSurfaceGetHeight(surface) == expected.height();
    }
    if (CFGetTypeID(contents) != CGImageGetTypeID()) return false;
    const auto image = (__bridge CGImageRef)layer.contents;
    return CGImageGetWidth(image) == expected.width() && CGImageGetHeight(image) == expected.height();
}
}

int CheckFullscreen(Application& app, ElementHost& host, RenderMode renderer) {
    using namespace std::chrono_literals;
    auto window = host.GetWindow();
    NSWindow* native = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if ([candidate.title isEqualToString:@"Figma   /   UI Preview"]) {
            native = candidate;
            break;
        }
    }
    if (!native) {
        std::fprintf(stderr, "Missing preview window\n");
        return 1;
    }
    NSView* view = native.contentView;
    if ([view isKindOfClass:NSVisualEffectView.class]) view = view.subviews.firstObject;
    if (!view) return 1;
    SkISize submitted{};
    bool correct = true;
    int frames = 0, fallbacks = 0;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& f) {
        const auto& m = f.metrics_;
        ++frames;
        if (renderer == RenderMode::GPU && f.render_mode_ == RenderMode::CPU) ++fallbacks;
        else correct &= f.render_mode_ == renderer;
        correct &= m.MatchesFrame(window->GetMetrics()) && f.gpu_readback_ == Window::Clock::duration{};
        std::printf("  %s %dx%d submit=%.2fms\n", f.render_mode_ == RenderMode::GPU ? "Metal" : "CPU",
                    m.pixel_width_, m.pixel_height_,
                    std::chrono::duration<double, std::milli>(f.submitted_ - f.draw_finished_).count());
        submitted = SkISize::Make(m.pixel_width_, m.pixel_height_);
        correct &= Covers(view, submitted);
    });
    const auto matches = [&] {
        const auto client = [native.contentView convertRectToBacking:native.contentView.bounds];
        const auto expected = SkISize::Make(std::lround(client.size.width), std::lround(client.size.height));
        return submitted == expected && NSEqualSizes(native.contentView.bounds.size, view.bounds.size) &&
               Covers(view, expected);
    };
    auto* center = NSNotificationCenter.defaultCenter;
    __block int transitions = 0;
    auto didChange = ^(NSNotification*) { ++transitions; };
    id enter = [center addObserverForName:NSWindowDidEnterFullScreenNotification
                                   object:native queue:nil usingBlock:didChange];
    id exit = [center addObserverForName:NSWindowDidExitFullScreenNotification
                                  object:native queue:nil usingBlock:didChange];
    const auto deadline = Window::Clock::now() + 5s;
    while ((!matches() || native.alphaValue == 0) && Window::Clock::now() < deadline && app.Pump(4ms)) {}
    correct &= matches();
    std::printf("initial %dx%d matched=%d visible=%d\n", submitted.width(), submitted.height(),
                int(correct), int(native.alphaValue != 0));
    int gaps = 0;
    for (int i = 0; i < 4 && correct; ++i) {
        const auto start = Window::Clock::now();
        const int before = frames;
        const int prior = gaps;
        [native toggleFullScreen:nil];
        do {
            @autoreleasepool {
                if (!app.Pump(3ms) || window->IsClosed()) { correct = false; break; }
                if (!matches()) ++gaps;
            }
        } while (transitions <= i && Window::Clock::now() - start < 5s);
        const bool full = (native.styleMask & NSWindowStyleMaskFullScreen) != 0;
        correct &= transitions == i + 1 && matches() && full == (i % 2 == 0) && frames > before;
        std::printf("AppKit %s %s submitted=%dx%d frames=%d mismatch_samples=%d settled=%d\n",
                    renderer == RenderMode::CPU ? "CPU" : "Metal", full ? "enter" : "exit",
                    submitted.width(), submitted.height(), frames-before, gaps-prior, int(correct));
    }
    [center removeObserver:enter];
    [center removeObserver:exit];
    window->SetFrameSubmissionCallback({});
    window->Close();
    std::printf("frames=%d software_repairs=%d\n", frames, fallbacks);
    return correct && gaps == 0 && fallbacks < frames ? 0 : 1;
}
}
