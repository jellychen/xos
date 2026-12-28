/**
 * @file appkit-menu.mm
 * @brief Verifies nonactivating multilevel menus through real AppKit window and event handlers.
 */

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-host.h"
#include "ui/view/x/menu-window.h"

#include "../../../common/functional/scope-exit.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>

#include <optional>

namespace XOS::UI {
namespace {

/**
 * @brief Deliver a native pointer message inside a menu's first row.
 * @param window Auxiliary AppKit panel under test.
 * @param type Mouse move or primary press/release.
 * @param y Top-down point in logical pixels. The default falls inside the first row.
 * @return True when the event was created and delivered to the content view.
 */
bool SendMenuPointer(NSWindow* window, NSEventType type, CGFloat y = 18) {
    auto*    view  = window.contentView;
    NSEvent* event = [NSEvent mouseEventWithType:type
                                        location:NSMakePoint(42, NSHeight(view.bounds) - y)
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:window.windowNumber
                                         context:nil
                                     eventNumber:0
                                      clickCount:1
                                        pressure:1];
    if (!view || !event) {
        return false;
    }
    switch (type) {
    case NSEventTypeMouseMoved:    [view mouseMoved:event]; return true;
    case NSEventTypeLeftMouseDown: [view mouseDown:event]; return true;
    case NSEventTypeLeftMouseUp:   [view mouseUp:event]; return true;
    default:                       return false;
    }
}

}

/**
 * @brief Hover through child panels and verify selecting a leaf closes the entire native cascade.
 * @param app AppKit application hosting the owner and its auxiliary windows.
 * @return True after positioning, interaction and ordered dismissal were observed.
 */
bool CheckAppKitMenuCascade(Application& app) {
    using namespace std::chrono_literals;
    @autoreleasepool {
        auto       window = app.OpenWindow({
                  .title_       = "NXR native menu owner",
                  .width_       = 320,
                  .height_      = 200,
                  .render_mode_ = RenderMode::GPU,
        });
        auto       root   = std::make_shared<Element>();
        const auto host   = ElementHost::Attach(window, root);
        const auto wait   = [&](const auto& ready) {
            const auto deadline = Window::Clock::now() + 2s;
            while (!ready() && Window::Clock::now() < deadline && app.Pump(20ms)) {
            }
            return ready();
        };
        if (!host) {
            return false;
        }
        const XOS::Common::ScopeExit close([&]() noexcept { window->Close(); });
        std::optional<RenderMode>    ownerRenderer;
        window->SetFrameSubmissionCallback(
            [&](const FrameSubmission& frame) { ownerRenderer = frame.render_mode_; });
        const XOS::Common::ScopeExit detach(
            [&]() noexcept { window->SetFrameSubmissionCallback({}); });
        if (!wait([&] { return ownerRenderer.has_value(); }) || ownerRenderer != RenderMode::GPU) {
            return false;
        }
        NSWindow* owner = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR native menu owner"]) {
                owner = candidate;
                break;
            }
        }
        int selection = 0;
        if (!owner ||
            !MenuWindow::Open(
                *root,
                {
                    {.text_ = "First",
                     .children_ =
                         {{.text_ = "Second",
                           .children_ =
                               {{.text_ = "Finish", .on_select_ = [&] { ++selection; }}}}}}
        },
                SkPoint::Make(16, 20),
                {.width_ = 150})) {
            return false;
        }
        const auto nextPanel = [&](NSWindow* parent) -> NSWindow* {
            if (!wait([&] {
                    return parent.childWindows.lastObject.contentView.layer.contents != nil;
                })) {
                return nil;
            }
            return parent.childWindows.lastObject;
        };
        const auto metalLayer = [](NSWindow* panel) -> CAMetalLayer* {
            for (CALayer* layer in panel.contentView.layer.sublayers) {
                if ([layer isKindOfClass:CAMetalLayer.class]) {
                    return static_cast<CAMetalLayer*>(layer);
                }
            }
            return nil;
        };
        NSWindow* first = nextPanel(owner);
        if (!first || metalLayer(first) || !SendMenuPointer(first, NSEventTypeMouseMoved) ||
            first.childWindows.count != 0 || !SendMenuPointer(first, NSEventTypeMouseMoved, 1)) {
            return false;
        }
        const auto dwell = Window::Clock::now() + 180ms;
        if (!wait([&] { return Window::Clock::now() >= dwell; }) || first.childWindows.count != 0 ||
            !SendMenuPointer(first, NSEventTypeMouseMoved)) {
            return false;
        }
        NSWindow* second = nextPanel(first);
        if (!second || metalLayer(second) || !SendMenuPointer(second, NSEventTypeLeftMouseDown) ||
            !SendMenuPointer(second, NSEventTypeLeftMouseUp) || second.childWindows.count != 1) {
            return false;
        }
        NSWindow* third = nextPanel(second);
        if (!third || metalLayer(third) || !SendMenuPointer(third, NSEventTypeLeftMouseDown) ||
            !SendMenuPointer(third, NSEventTypeLeftMouseUp) || selection != 1 ||
            !wait([&] { return owner.childWindows.count == 0; })) {
            return false;
        }
        const auto key = [&](TextCommand command) {
            return host->OnTextInput(MakeTextCommand(command));
        };
        if (!MenuWindow::Open(*root, {{.text_ = "Actions",
                .children_ = {{.text_ = "Finish", .on_select_ = [&] { ++selection; }}}}},
                SkPoint::Make(16, 20)) || !(first = nextPanel(owner)) || !key(TextCommand::DOWN) ||
            !key(TextCommand::RIGHT) || !nextPanel(first) || !key(TextCommand::LEFT) ||
            !wait([&] { return !first.childWindows.count; }) || !key(TextCommand::RIGHT) ||
            !nextPanel(first) || !key(TextCommand::ENTER) || selection != 2 ||
            !wait([&] { return owner.childWindows.count == 0; })) {
            return false;
        }
        if (!MenuWindow::Open(
                *root,
                {{.text_ = "GPU menu"}},
                SkPoint::Make(16, 20),
                {.render_mode_ = RenderMode::GPU}) ||
            !wait([&] {
                const auto layer = metalLayer(owner.childWindows.lastObject);
                return layer && layer.drawableSize.width > 0;
            })) {
            return false;
        }
        MenuWindow::Close(*root);
        return wait([&] { return owner.childWindows.count == 0; });
    }
}

}
