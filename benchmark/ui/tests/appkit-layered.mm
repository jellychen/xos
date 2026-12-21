/**
 * @file appkit-layered.mm
 * @brief Verifies the startup renderer preference and transparent native frames on AppKit.
 */

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/canvas.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <chrono>
#include <cmath>
#include <iostream>

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

/**
 * @brief Supplies AppKit's destination callbacks with an isolated test dragging pasteboard.
 */
@interface NXRTestFileDrag : NSObject
@property(nonatomic) NSPoint draggingLocation;
@property(nonatomic) NSDragOperation draggingSourceOperationMask;
@property(nonatomic, strong) NSPasteboard* draggingPasteboard;
@end

@implementation NXRTestFileDrag
@end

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
    const bool hasMaterial = options.backdrop_ != WindowBackdrop::NONE;
    auto* effect = hasMaterial && [native.contentView isKindOfClass:NSVisualEffectView.class]
                       ? static_cast<NSVisualEffectView*>(native.contentView) : nil;
    const auto state = window->GetBackdropState();
    if (state.requested_ != options.backdrop_ || state.effective_ != window->GetBackdrop() ||
        state.provider_ != (hasMaterial ? WindowBackdropProvider::APPKIT : WindowBackdropProvider::NONE) ||
        !state.transparent_ || state.IsFallback() ||
        window->GetBackdrop() != options.backdrop_ || (hasMaterial &&
        (!effect || effect.blendingMode != NSVisualEffectBlendingModeBehindWindow ||
         effect.state != NSVisualEffectStateFollowsWindowActiveState ||
         effect.material != (options.backdrop_ == WindowBackdrop::SIDEBAR ?
                                 NSVisualEffectMaterialSidebar : NSVisualEffectMaterialPopover)))) {
        return false;
    }
    auto* foreground = effect ? effect.subviews.firstObject : native.contentView;
    const auto backing = foreground.layer;
    if (!backing || native.alphaValue != 0 || native.opaque ||
        native.backgroundColor.alphaComponent != 0 || backing.opaque ||
        static_cast<bool>(native.styleMask & NSWindowStyleMaskTitled) != !options.layered_ ||
        native.firstResponder != foreground) {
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
    const bool       initial = firstSubmission && native.alphaValue == 1;
    WindowAppearance appearance;
    window->SetAppearanceCallback([&](WindowAppearance value) { appearance = value; });
    native.appearance             = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    const auto appearanceDeadline = Window::Clock::now() + 1s;
    while (!appearance.dark_ && Window::Clock::now() < appearanceDeadline && app.Pump(15ms)) {
    }
    const bool followsDark   = appearance.dark_;
    native.appearance        = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    const auto lightDeadline = Window::Clock::now() + 1s;
    while (appearance.dark_ && Window::Clock::now() < lightDeadline && app.Pump(15ms)) {
    }
    const bool followsLight = !appearance.dark_;
    window->SetAppearanceCallback({});
    [native setContentSize:NSMakeSize(240, 160)];
    const bool resized = waitForSize(240, 160) && hasAlpha() &&
                         (!effect || NSEqualRects(effect.bounds, foreground.frame));
    window->SetFrameSubmissionCallback({});
    window->Close();
    if (!initial || !resized || !correctMode || !followsDark || !followsLight) {
        std::cerr << options.title_ << ": initial=" << initial << ", resized=" << resized
                  << ", first submission=" << firstSubmission << ", alpha=" << native.alphaValue
                  << ", appearance=" << followsDark << "/" << followsLight
                  << ", selected renderer=" << correctMode << ", submissions=" << submissions
                  << '\n';
    }
    return initial && resized && correctMode && followsDark && followsLight;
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

/**
 * @brief Exercise platform-owned materials with both Skia renderers and normal window chrome.
 * @param app Native desktop session driving layout, input and submission.
 * @return True when the materials survive appearance changes and resizing.
 */
bool CheckAppKitVisualEffects(Application& app) {
    @autoreleasepool {
        return CheckLayeredFrames(app, {.title_ = "NXR AppKit popover material",
                                        .width_ = 180,
                                        .height_ = 120,
                                        .render_mode_ = RenderMode::CPU,
                                        .backdrop_ = WindowBackdrop::TRANSIENT}, RenderMode::CPU) &&
               CheckLayeredFrames(app, {.title_ = "NXR AppKit sidebar material",
                                        .width_ = 180,
                                        .height_ = 120,
                                        .backdrop_ = WindowBackdrop::SIDEBAR}, RenderMode::GPU);
    }
}

/**
 * @brief Call the AppKit drop receiver with a real file-URL pasteboard and verify opt-in.
 * @param app Native AppKit desktop loop.
 * @return True when only the enabled destination receives the file paths.
 */
bool CheckAppKitFileDrop(Application& app) {
    @autoreleasepool {
        using namespace std::chrono_literals;
        const auto window = app.OpenWindow({.title_ = "NXR file drop test", .width_ = 180,
                                            .height_ = 120, .render_mode_ = RenderMode::CPU,
                                            .backdrop_ = WindowBackdrop::SIDEBAR});
        const auto root = std::make_shared<CanvasView>();
        const auto host = ElementHost::Attach(window, root);
        if (!host) {
            return false;
        }
        bool ready = false;
        window->SetFrameSubmissionCallback([&](const FrameSubmission&) { ready = true; });
        const auto deadline = Window::Clock::now() + 2s;
        while (!ready && Window::Clock::now() < deadline && app.Pump(15ms)) {
        }
        window->SetFrameSubmissionCallback({});
        NSView* foreground = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR file drop test"]) {
                foreground = candidate.contentView.subviews.firstObject;
                break;
            }
        }
        if (!ready || !foreground) {
            window->Close();
            return false;
        }
        auto* url = [NSURL fileURLWithPath:@"/tmp/拖放说明.md"];
        auto* sender = [NXRTestFileDrag new];
        sender.draggingLocation = [foreground convertPoint:NSMakePoint(20, 20) toView:nil];
        sender.draggingSourceOperationMask = NSDragOperationCopy;
        sender.draggingPasteboard = NSPasteboard.pasteboardWithUniqueName;
        if (![sender.draggingPasteboard writeObjects:@[url]]) {
            window->Close();
            return false;
        }
        int deliveries = 0;
        root->AddEventListener("file-drop", EventPhase::TARGET, [&](ViewEvent& event) {
            const auto& file = std::get<FileDropEvent>(event.GetValue());
            deliveries += file.paths_.size() == 1 &&
                          file.paths_.front() == std::filesystem::path(url.fileSystemRepresentation) &&
                          file.position_ == SkPoint::Make(20, 20);
        });
        const auto session = (id<NSDraggingInfo>)sender;
        const bool rejected = [foreground draggingEntered:session] == NSDragOperationNone &&
                              ![foreground performDragOperation:session];
        root->SetAcceptsFileDrop(true);
        const bool accepted = [foreground draggingUpdated:session] == NSDragOperationCopy &&
                              [foreground performDragOperation:session] && deliveries == 1;
        window->Close();
        return rejected && accepted;
    }
}

}
