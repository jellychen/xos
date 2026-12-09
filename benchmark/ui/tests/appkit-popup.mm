/**
 * @file appkit-popup.mm
 * @brief Verifies native dropdown placement, input and teardown on AppKit.
 */

#include "common/functional/scope-exit.h"
#include "ui/platform/application.h"
#include "ui/platform/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/basic/combo-box.h"

#include <cmath>
#include <string_view>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

namespace XOS::UI {
namespace {

/**
 * @brief Pump native events until a condition is observable or the desktop stops responding.
 * @param app Application hosting the native fixture.
 * @param ready Condition checked after each dispatch.
 * @return True if the expected state was reached before the deadline.
 */
bool WaitForPopupState(Application& app, const auto& ready) {
    using namespace std::chrono_literals;
    const auto deadline = Window::Clock::now() + 1s;
    while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
    }
    return ready();
}

/**
 * @brief Convert an element rectangle from top-down layout to the native screen.
 * @param owner Window displaying the anchor.
 * @param bounds Element bounds in the owner's client area.
 * @return Screen rectangle in AppKit coordinates.
 */
NSRect ToScreen(NSWindow* owner, SkRect bounds) {
    const auto local = NSMakeRect(bounds.left(), bounds.top(), bounds.width(), bounds.height());
    return [owner convertRectToScreen:[owner.contentView convertRect:local toView:nil]];
}

/**
 * @brief Dispatch a primary mouse gesture to an AppKit window.
 * @param window Native window receiving the event.
 * @param x Client-local horizontal coordinate in points.
 * @param y Client-local top-down vertical coordinate in points.
 */
void Click(NSWindow* window, CGFloat x, CGFloat y) {
    const auto point = [window.contentView convertPoint:NSMakePoint(x, y) toView:nil];
    for (const auto type : {NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp}) {
        const auto event = [NSEvent mouseEventWithType:type
                                              location:point
                                         modifierFlags:0
                                             timestamp:NSProcessInfo.processInfo.systemUptime
                                          windowNumber:window.windowNumber
                                               context:nil
                                           eventNumber:0
                                            clickCount:1
                                              pressure:type == NSEventTypeLeftMouseDown ? 1 : 0];
        [window sendEvent:event];
    }
}

}

/**
 * @brief Check native dropdown lifetime, monitor-edge reflow and nonactivating input.
 * @param app Application hosting real AppKit windows.
 * @param failure Receives the phase that did not match the native behavior.
 * @return True when placement and interaction succeed across opening, movement and teardown.
 */
bool CheckAppKitToolPopup(Application& app, std::string_view& failure) {
    constexpr float kGap   = 3;
    NSString* const kTitle = @"NXR AppKit popup check";
    auto            window = app.OpenWindow(
        {.title_       = "NXR AppKit popup check",
                    .width_       = 360,
                    .height_      = 200,
                    .borderless_  = true,
                    .render_mode_ = RenderMode::CPU});
    if (!window) {
        failure = "create the owner window";
        return false;
    }
    const XOS::Common::ScopeExit close([&]() noexcept { window->Close(); });

    NSWindow* native = nil;
    for (NSWindow* candidate in NSApp.windows) {
        if ([candidate.title isEqualToString:kTitle]) {
            native = candidate;
            break;
        }
    }
    if (!native || !native.screen) {
        failure = "resolve the owner and its screen";
        return false;
    }
    const auto work   = native.screen.visibleFrame;
    const auto origin = NSMakePoint(NSMinX(work) + 24, NSMidY(work) - 36);
    [native setFrameOrigin:origin];

    auto root   = std::make_shared<ElementGroup>();
    auto combo  = std::make_shared<ComboBox>();
    auto behind = std::make_shared<Button>("Outside");
    if (!combo->SetItems({"One", "Two", "Three", "Four"}) || !combo->SetSelectedIndex(0) ||
        !combo->SetOptionsGap(kGap) || !combo->SetAttribute("position", "absolute") ||
        !combo->SetAttribute("left", "24") || !combo->SetAttribute("top", "128") ||
        !combo->SetSize("50%", "32") || !behind->SetSize("100", "32") || !root->AddChild(behind) ||
        !root->AddChild(combo)) {
        failure = "configure the dropdown and its sibling";
        return false;
    }
    int clicks = 0;
    behind->SetOnClick([&] { ++clicks; });
    auto       host      = ElementHost::Attach(window, root);
    const auto menuCount = [&] { return native.childWindows.count; };
    const auto key       = [&](TextCommand command) {
        return host->OnTextInput(MakeTextCommand(command));
    };
    const auto anchor = [&] { return ToScreen(native, combo->GetBounds()); };
    if (!host ||
        !WaitForPopupState(
            app, [&] { return native.keyWindow && combo->GetBounds().width() == 180; }) ||
        !combo->RequestFocus() || !combo->OpenOptions() ||
        !WaitForPopupState(app, [&] { return menuCount() == 1; })) {
        failure = "open one tool panel without transferring keyboard focus";
        return false;
    }
    NSWindow*  menu  = native.childWindows.firstObject;
    const auto below = [&] { return std::abs(NSMinY(anchor()) - NSMaxY(menu.frame) - kGap) < 1; };
    const auto above = [&] { return std::abs(NSMinY(menu.frame) - NSMaxY(anchor()) - kGap) < 1; };
    if (![menu isKindOfClass:[NSPanel class]] || menu.keyWindow || !native.keyWindow ||
        menu.opaque || !menu.hasShadow || !below()) {
        failure =
            "show a non-key AppKit panel with a transparent shape and shadow below its anchor";
        return false;
    }

    [native setContentSize:NSMakeSize(440, 200)];
    if (!WaitForPopupState(app, [&] {
            return combo->GetBounds().width() == 220 && NSWidth(menu.frame) == 220 && below();
        })) {
        failure = "follow the control's responsive width while the owner resizes";
        return false;
    }
    // Move only the owner origin. No layout edit or input should be required to flip the panel.
    [native setFrameOrigin:NSMakePoint(origin.x, NSMinY(work) + 6)];
    if (!WaitForPopupState(app, above) || menuCount() != 1 || menu.keyWindow) {
        failure = "flip the existing panel above the anchor after an origin-only move";
        return false;
    }
    [native setFrameOrigin:origin];
    if (!WaitForPopupState(app, below) || !native.keyWindow || !key(TextCommand::DOWN) ||
        combo->GetSelectedIndex() != 0 || !key(TextCommand::ESCAPE) || combo->IsOpen() ||
        !WaitForPopupState(app, [&] { return menuCount() == 0; })) {
        failure = "reposition back and dismiss keyboard preview without committing it";
        return false;
    }

    if (!combo->OpenOptions() || !WaitForPopupState(app, [&] {
            return native.childWindows.firstObject.contentView.layer.contents != nil;
        })) {
        failure = "paint the reopened menu in its own native window";
        return false;
    }
    Click(native.childWindows.firstObject, 40, 48);
    if (combo->GetSelectedIndex() != 1 || combo->IsOpen() || !native.keyWindow ||
        !WaitForPopupState(app, [&] { return menuCount() == 0; })) {
        failure = "commit an option through native pointer input and keep the owner key";
        return false;
    }

    for (int index = 0; index < 8; ++index) {
        if (!combo->OpenOptions() || !key(TextCommand::ESCAPE) || combo->IsOpen()) {
            failure = "reopen and cancel repeatedly before AppKit releases retired panels";
            return false;
        }
    }
    if (!WaitForPopupState(app, [&] { return menuCount() == 0; }) || !combo->OpenOptions()) {
        failure = "release retired panels without leaving a stale child window";
        return false;
    }
    Click(native, 15, 15);
    if (combo->IsOpen() || clicks != 0 ||
        !WaitForPopupState(app, [&] { return menuCount() == 0; })) {
        failure = "consume the complete outside click while dismissing the tool panel";
        return false;
    }
    Click(native, 15, 15);
    if (clicks != 1 || !combo->OpenOptions()) {
        failure = "deliver the next press and reopen the dropdown";
        return false;
    }
    combo->SetVisible(false);
    if (!WaitForPopupState(app, [&] { return !combo->IsOpen() && menuCount() == 0; })) {
        failure = "remove the native panel after its anchor becomes hidden";
        return false;
    }
    return true;
}

}
