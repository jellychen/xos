/**
 * @file chat-appkit-window.mm
 * @brief Drives the native chat window and its AppKit keyboard queue during benchmarks.
 */

#include "ui/platform/application.h"

#include <chrono>
#include <cmath>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Queued keyboard sample identified by its timestamp and virtual key.
 */
std::optional<std::pair<NSTimeInterval, unsigned short>> queuedKey;

/**
 * @brief Find the benchmark window among this application's owned windows.
 * @param title UTF-8 title of the chat window in this process.
 * @return Matching AppKit window, or nil when it was not found.
 */
NSWindow* FindChatWindow(std::string_view title) {
    NSString* name = [[NSString alloc] initWithBytes:title.data()
                                              length:title.size()
                                            encoding:NSUTF8StringEncoding];
    for (NSWindow* window in NSApp.windows) {
        if ([window.title isEqualToString:name]) {
            return window;
        }
    }
    return nil;
}

}

/**
 * @brief Limit benchmark-window key events to events queued by the benchmark itself.
 * @param title Title of the benchmark window in this process.
 * @return Callback that removes the local monitor, or empty if setup failed.
 */
std::function<void()> MonitorAppKitChatKeyboard(std::string_view title) {
    auto* window = FindChatWindow(title);
    if (!window) {
        return {};
    }
    auto filter = ^NSEvent*(NSEvent* event) {
      NSWindow* recipient = event.window ?: NSApp.keyWindow;
      if (recipient != window) {
          return event;
      }
      // The event queue can recreate NSEvent objects. Match the metadata it preserves.
      constexpr NSTimeInterval kTimestampTolerance = 0.000001;
      if (!queuedKey || event.keyCode != queuedKey->second ||
          std::abs(event.timestamp - queuedKey->first) > kTimestampTolerance) {
          return nil;
      }
      queuedKey.reset();
      return event;
    };
    id monitor = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown handler:filter];
    if (!monitor) {
        return {};
    }
    return [monitor] {
        [NSEvent removeMonitor:monitor];
        queuedKey.reset();
    };
}

/**
 * @brief Obtain actual AppKit keyboard focus before timing native edits.
 * @param app Application pumping native activation and key-window events.
 * @param title Title of the benchmark window owned by the application.
 * @return True if the fixture became the foreground keyboard recipient.
 */
bool FocusAppKitChatKeyboard(Application& app, std::string_view title) {
    using namespace std::chrono_literals;
    auto* window = FindChatWindow(title);
    if (!window) {
        return false;
    }
    if (!NSApp.active) {
        if (@available(macOS 14, *)) {
            [NSApp activate];
        } else {
            [NSApp activateIgnoringOtherApps:YES];
        }
    }
    [window makeKeyAndOrderFront:nil];
    const auto deadline = Window::Clock::now() + 1s;
    while ((!NSApp.active || !window.keyWindow) && Window::Clock::now() < deadline &&
           app.Pump(15ms)) {
    }
    return NSApp.active && window.keyWindow;
}

/**
 * @brief Apply a client size without a maximize animation.
 * @param title UTF-8 title of the chat window in this process.
 * @param width Requested client width in points.
 * @param height Requested client height in points.
 * @return True when the window was found and AppKit accepted the size.
 */
bool ResizeAppKitChatWindow(std::string_view title, int width, int height) {
    NSWindow*  window    = FindChatWindow(title);
    const auto requested = NSMakeSize(width, height);
    [window setContentSize:requested];
    return window && NSEqualSizes(window.contentView.bounds.size, requested);
}

/**
 * @brief Queue an AppKit key event for the chat window's normal first responder.
 * @param title Title of the benchmark window in this process.
 * @param insertion True for typing a, false for Backspace.
 * @return True when the AppKit event was queued.
 */
bool QueueAppKitChatKey(std::string_view title, bool insertion) {
    NSWindow* window = FindChatWindow(title);
    if (!NSApp.active || !window.keyWindow) {
        return false;
    }
    NSString*  characters = insertion ? @"a" : @"\x7f";
    const auto keyCode    = static_cast<unsigned short>(insertion ? kVK_ANSI_A : kVK_Delete);
    NSEvent*   event      = [NSEvent keyEventWithType:NSEventTypeKeyDown
                                      location:NSZeroPoint
                                 modifierFlags:0
                                     timestamp:NSProcessInfo.processInfo.systemUptime
                                  windowNumber:window.windowNumber
                                       context:nil
                                    characters:characters
                   charactersIgnoringModifiers:characters
                                     isARepeat:NO
                                       keyCode:keyCode];
    if (!event) {
        return false;
    }
    queuedKey.emplace(event.timestamp, event.keyCode);
    [NSApp postEvent:event atStart:NO];
    return true;
}

}
