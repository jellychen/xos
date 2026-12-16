/**
 * @file native-window.mm
 * @brief Verify native window geometry and session behavior inside the test process.
 */

#include "native-window.h"
#include <app/pocket-folder/interaction/main/desktop.h>
#include <components/ui/platform/backend/macos/appkit-window.h>

#include <cmath>
#include <cstdio>
#include <initializer_list>

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace XOS::PocketFolder::Detail {

/**
 * @brief Exercise the same delegate path as a native quit request.
 * @return True when the desktop controller retains the event loop.
 */
bool RequestQuit() {
    return [NSApp.delegate respondsToSelector:@selector(applicationShouldTerminate:)] &&
           [NSApp.delegate applicationShouldTerminate:NSApp] == NSTerminateCancel;
}

/**
 * @brief Verify a system sheet belongs to the test window and cancel it.
 * @param desktop Test session owning the panel.
 * @param mode Zero for open, one for directory and two for save.
 * @param firstRun Check the file type filter or destination title on the welcome screen.
 * @return True when the requested native mode is active.
 */
bool CheckPanel(Desktop& desktop, unsigned mode, bool firstRun) {
    auto*     window = dynamic_cast<UI::Detail::AppKitWindow*>(desktop.window_.get());
    NSWindow* sheet  = window ? window->NativeWindow().attachedSheet : nil;
    if (![sheet isKindOfClass:NSSavePanel.class]) {
        return false;
    }
    auto* panel = (NSSavePanel*)sheet;
    if (mode < 2) {
        auto* open = (NSOpenPanel*)sheet;
        if (![sheet isKindOfClass:NSOpenPanel.class] || open.canChooseDirectories != (mode == 1) ||
            open.canChooseFiles != (mode == 0) || open.allowsMultipleSelection) {
            return false;
        }
    } else if (
        [sheet isKindOfClass:NSOpenPanel.class] ||
        ![panel.nameFieldStringValue isEqualToString:@"copy.txt"]) {
        return false;
    }
    if (firstRun && mode == 0) {
        if (@available(macOS 11.0, *)) {
            if (panel.allowedContentTypes.count != 1 ||
                ![panel.allowedContentTypes.firstObject.preferredFilenameExtension
                    isEqualToString:@"strata"]) {
                return false;
            }
        }
    }
    if (firstRun && mode == 1 && ![panel.message hasSuffix:@"旅行照片.strata"]) {
        return false;
    }
    [panel cancel:nil];
    return true;
}

/**
 * @brief Query the visibility of the running test application.
 * @return True after AppKit has hidden the application.
 */
bool Hidden() {
    return NSApp.hidden;
}

/**
 * @brief Return the visible key window for this process.
 * @return Stable positive window number, or zero while inactive.
 */
long ActiveWindow() {
    NSWindow* window = NSApp.keyWindow;
    if (window && window.visible && !window.miniaturized) {
        std::printf(
            "AppKit active=%d visible=%d key=%d window=%ld\n",
            NSApp.active,
            window.visible,
            window.keyWindow,
            static_cast<long>(window.windowNumber));
    }
    return NSApp.active && window.visible && !window.miniaturized ? window.windowNumber : 0;
}

/**
 * @brief Compare the main window's client area, native frame and compositor rectangle.
 * @return True when AppKit can lay out the entire 1060 by 670 client area.
 */
bool AuditOwner() {
    for (NSWindow* window in NSApp.windows) {
        if (!window.visible || window.parentWindow ||
            !NSEqualSizes(window.contentView.bounds.size, NSMakeSize(1060, 670))) {
            continue;
        }
        const auto frame    = window.frame.size;
        const auto client   = window.contentView.bounds.size;
        const auto display  = [window.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        NSArray*   entries  = CFBridgingRelease(CGWindowListCopyWindowInfo(
            kCGWindowListOptionIncludingWindow, static_cast<CGWindowID>(window.windowNumber)));
        CGRect     reported = CGRectZero;
        for (NSDictionary* item in entries) {
            if ([item[@"kCGWindowNumber"] integerValue] == window.windowNumber) {
                CGRectMakeWithDictionaryRepresentation(
                    (__bridge CFDictionaryRef)item[@"kCGWindowBounds"], &reported);
            }
        }
        std::printf(
            "AppKit owner frame=%.0fx%.0f client=%.0fx%.0f scale=%.1f compositor=%.0fx%.0f "
            "display-asleep=%d\n",
            frame.width,
            frame.height,
            client.width,
            client.height,
            window.backingScaleFactor,
            reported.size.width,
            reported.size.height,
            CGDisplayIsAsleep(display));
        for (const auto type :
             {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton}) {
            NSButton*  button = [window standardWindowButton:type];
            const auto bounds = [button convertRect:button.bounds toView:nil];
            const auto center = client.height - NSMidY(bounds);
            const auto inside = NSContainsRect(button.superview.bounds, button.frame);
            std::printf(
                "AppKit button=%ld y=%.2f contained=%d\n", static_cast<long>(type), center, inside);
            if (!button || button.hidden || !inside || std::abs(center - 23.0) > 0.25) {
                return false;
            }
        }
        return NSEqualSizes(frame, NSMakeSize(1060, 670)) && NSEqualSizes(frame, client);
    }
    return false;
}

/**
 * @brief Resolve the visible unoccluded test owner without taking keyboard focus.
 * @return Native window identifier for the test process, zero if unavailable.
 */
long HistoryWindow() {
    for (NSWindow* window in NSApp.windows) {
        if (window.visible && window.frame.size.width == 1060 && window.frame.size.height == 670 &&
            window.parentWindow == nil && !window.childWindows.count) {
            return window.windowNumber;
        }
    }
    return 0;
}

/**
 * @brief Launch a second copy of the test executable with the isolated lock directory.
 * @param profile Absolute path for the test session.
 * @return True after the child reports that it notified the primary process.
 */
bool Secondary(const char* profile) {
    NSTask* process       = [[NSTask alloc] init];
    process.executableURL = NSBundle.mainBundle.executableURL;
    process.arguments     = @[ @"--notify", [NSString stringWithUTF8String:profile] ];
    if (![process launchAndReturnError:nil]) {
        return false;
    }
    [process waitUntilExit];
    return process.terminationReason == NSTaskTerminationReasonExit &&
           process.terminationStatus == 0;
}

/**
 * @brief Check the test process's sole modal against its native parent and layout.
 * @param step Zero-based modal index.
 * @param width Expected full-size content width in points.
 * @param height Expected full-size content height in points.
 * @return True when client title controls, dimensions and placement are correct.
 */
bool AuditModal(unsigned step, int width, int height) {
    for (NSWindow* child in NSApp.windows) {
        NSWindow* owner = child.parentWindow;
        if (!owner || !child.visible || !owner.visible || owner.childWindows.count != 1) {
            continue;
        }

        // A second native title bar would consume client pixels or collide with client actions.
        const auto frame   = child.frame;
        const auto content = child.contentView.bounds;
        const auto dx      = NSMidX(frame) - NSMidX(owner.frame);
        const auto dy      = NSMidY(frame) - NSMidY(owner.frame);
        const bool hidden  = [child standardWindowButton:NSWindowCloseButton].hidden &&
                             [child standardWindowButton:NSWindowMiniaturizeButton].hidden &&
                             [child standardWindowButton:NSWindowZoomButton].hidden;
        std::printf(
            "AppKit form=%u window=%ld frame=%.0fx%.0f content=%.0fx%.0f center=(%.1f,%.1f) "
            "custom=%d key=%d\n",
            step,
            static_cast<long>(child.windowNumber),
            NSWidth(frame),
            NSHeight(frame),
            NSWidth(content),
            NSHeight(content),
            dx,
            dy,
            hidden,
            child.keyWindow);
        std::fflush(stdout);
        return hidden && NSWidth(frame) == width && NSHeight(frame) == height &&
               NSWidth(content) == width && NSHeight(content) == height && std::abs(dx) <= .5 &&
               std::abs(dy) <= .5;
    }
    return false;
}

}  // namespace XOS::PocketFolder::Detail
