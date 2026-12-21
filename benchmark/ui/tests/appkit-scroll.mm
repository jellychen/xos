/**
 * @file appkit-scroll.mm
 * @brief Verifies native AppKit momentum routing and high-resolution wheel damping.
 */

#include "common/functional/scope-exit.h"
#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/list-view.h"
#include "ui/view/controller/basic/label.h"

#import <AppKit/AppKit.h>
#import <CoreGraphics/CoreGraphics.h>

namespace XOS::UI {
namespace {

/**
 * @brief Deliver a Quartz scroll packet directly to the framework's native drawing view.
 * @param view Live AppKit drawing view receiving scroll input.
 * @param x Horizontal position in view-local points.
 * @param delta Vertical distance in logical pixels, positive when scrolling down.
 * @param contact Quartz contact phase, or zero during momentum.
 * @param momentum Quartz system momentum phase, or zero during contact.
 * @return True when AppKit decoded the scroll packet and it reached the drawing view.
 */
bool SendNativeScroll(NSView* view, CGFloat x, int delta, int contact, int momentum) {
    const auto native = CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitPixel, 1, -delta);
    if (!native) {
        return false;
    }
    const XOS::Common::ScopeExit release([&]() noexcept { CFRelease(native); });
    CGEventSetIntegerValueField(native, kCGScrollWheelEventScrollPhase, contact);
    CGEventSetIntegerValueField(native, kCGScrollWheelEventMomentumPhase, momentum);
    const auto point       = [view convertPoint:NSMakePoint(x, 40) toView:nil];
    const auto mainDisplay = CGDisplayBounds(CGMainDisplayID());
    // The synthetic event has no window number. Encode the point so AppKit's screen-space
    // conversion yields the same numeric coordinates a window event would carry.
    CGEventSetLocation(native, CGPointMake(point.x, CGRectGetHeight(mainDisplay) - point.y));
    NSEvent* event = [NSEvent eventWithCGEvent:native];
    if (!event) {
        return false;
    }
    [view scrollWheel:event];
    return true;
}

}

/**
 * @brief Exercise native phase translation and scroll ownership in two real AppKit viewports.
 * @param app Active AppKit application fixture.
 * @return True when native momentum keeps its receiver and unphased wheel motion is paced.
 */
bool CheckAppKitScrollRouting(Application& app) {
    using namespace std::chrono_literals;
    NSString* const title  = @"NXR AppKit momentum routing";
    const auto      window = app.OpenWindow(
        {.title_       = "NXR AppKit momentum routing",
              .width_       = 320,
              .height_      = 240,
              .render_mode_ = RenderMode::CPU});
    if (!window) {
        return false;
    }
    const XOS::Common::ScopeExit close([&]() noexcept { window->Close(); });
    const auto                   root  = std::make_shared<ElementGroup>();
    const auto                   left  = std::make_shared<ListView>();
    const auto                   right = std::make_shared<ListView>();
    if (!root->SetAttribute("flex-direction", "row")) {
        return false;
    }
    for (const auto& list : {left, right}) {
        if (!list->SetAttribute("width", "50%") || !root->AddChild(list) ||
            !list->SetItems(
                50000, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {})) {
            return false;
        }
    }
    const auto host = ElementHost::Attach(window, root);
    if (!host) {
        return false;
    }
    const auto deadline = Window::Clock::now() + 2s;
    while (left->GetBounds().isEmpty() && Window::Clock::now() < deadline && app.Pump(8ms)) {
    }
    NSView* view = nil;
    for (NSWindow* native in NSApp.windows) {
        if ([native.title isEqualToString:title]) {
            view = native.contentView;
            break;
        }
    }
    if (!view || left->GetBounds().isEmpty() ||
        !SendNativeScroll(view, 40, 18, kCGScrollPhaseBegan, 0) || left->GetScrollOffset() != 18 ||
        !SendNativeScroll(view, 40, 0, kCGScrollPhaseEnded, 0) ||
        !SendNativeScroll(view, 200, 8, 0, kCGMomentumScrollPhaseBegin) ||
        !SendNativeScroll(view, 200, 4, 0, kCGMomentumScrollPhaseContinue) ||
        !SendNativeScroll(view, 200, 2, 0, kCGMomentumScrollPhaseEnd) ||
        !SendNativeScroll(view, 200, 4, 0, kCGMomentumScrollPhaseContinue) ||
        left->GetScrollOffset() != 18 || !left->IsScrollAnimating() || right->GetScrollOffset() != 0) {
        return false;
    }

    bool momentumSubmitted = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        momentumSubmitted |= frame.display_paced_ && left->GetScrollOffset() == 32;
    });
    const XOS::Common::ScopeExit clearCallback(
        [&]() noexcept { window->SetFrameSubmissionCallback({}); });
    const auto momentumDeadline = Window::Clock::now() + 2s;
    while (!momentumSubmitted && Window::Clock::now() < momentumDeadline && app.Pump(8ms)) {
    }
    if (!momentumSubmitted || left->IsScrollAnimating() || right->GetScrollOffset() != 0) {
        return false;
    }

    // A pixel wheel without AppKit phases should coast on native ticks in its current viewport.
    bool intermediate = false;
    bool settled      = false;
    window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
        if (frame.display_paced_) {
            const auto offset = right->GetScrollOffset();
            intermediate |= offset > 0 && offset < 24;
            settled |= offset == 24 && !right->IsScrollAnimating();
        }
    });
    if (!window->HasVSync() || !SendNativeScroll(view, 200, 24, 0, 0) ||
        right->GetScrollOffset() != 0 || !right->IsScrollAnimating()) {
        return false;
    }
    const auto settleDeadline = Window::Clock::now() + 2s;
    while (!settled && Window::Clock::now() < settleDeadline && app.Pump(8ms)) {
    }
    return intermediate && settled && left->GetScrollOffset() == 32;
}
}
