/**
 * @file chat-appkit-window.mm
 * @brief Drives the native chat window and its AppKit keyboard queue during benchmarks.
 */

#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <dispatch/dispatch.h>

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
 * @brief Observe keyboard focus and request activation on the main event loop.
 * @param title Title of the benchmark window owned by the application.
 * @param ready Callback invoked once when the window is the foreground keyboard recipient.
 * @return Cancellation callback, or empty if the window is unavailable.
 */
std::function<void()> AwaitAppKitChatKeyboard(std::string_view title, std::function<void()> ready) {
    auto* window = FindChatWindow(title);
    if (!window || !ready) {
        return {};
    }

    const auto pending = std::make_shared<std::function<void()>>(std::move(ready));
    auto       check   = ^{
      if (*pending && NSApp.active && window.keyWindow) {
          auto callback = std::exchange(*pending, std::function<void()>{});
          callback();
      }
    };
    auto schedule = ^(NSNotification*) {
      // AppKit can deliver either notification synchronously during activation.
      dispatch_async(dispatch_get_main_queue(), check);
    };
    auto* center = NSNotificationCenter.defaultCenter;
    id    active = [center addObserverForName:NSApplicationDidBecomeActiveNotification
                                    object:NSApp
                                     queue:NSOperationQueue.mainQueue
                                usingBlock:schedule];
    id    key    = [center addObserverForName:NSWindowDidBecomeKeyNotification
                                 object:window
                                  queue:NSOperationQueue.mainQueue
                             usingBlock:schedule];

    // Starting from a frame callback is safe once the native paint has returned.
    dispatch_async(dispatch_get_main_queue(), ^{
      if (!*pending) {
          return;
      }
      if (!NSApp.active) {
          if (@available(macOS 14, *)) {
              [NSApp activate];
          } else {
              [NSApp activateIgnoringOtherApps:YES];
          }
      }
      [window makeKeyAndOrderFront:nil];
      check();
    });
    return [pending, center, active, key] {
        *pending = {};
        [center removeObserver:active];
        [center removeObserver:key];
    };
}

/**
 * @brief Identify the native focus condition that prevented keyboard sampling.
 * @param title Title of the benchmark window owned by the application.
 * @return Current foreground application and key-window state for failure diagnostics.
 */
std::string GetAppKitChatKeyboardFocusDetails(std::string_view title) {
    auto*       window = FindChatWindow(title);
    const char* frontmost =
        NSWorkspace.sharedWorkspace.frontmostApplication.bundleIdentifier.UTF8String;
    return std::string("AppKit foreground=") + (frontmost ? frontmost : "unknown") +
           ", benchmark active=" + (NSApp.active ? "yes" : "no") +
           ", benchmark key window=" + (window ? (window.keyWindow ? "yes" : "no") : "closed");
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
