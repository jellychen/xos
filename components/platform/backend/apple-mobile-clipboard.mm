/**
 * @file apple-mobile-clipboard.mm
 * @brief Reads, writes, and observes the UIKit general pasteboard.
 */

#include "apple-observation.h"
#include "apple-system.h"

#import <UIKit/UIKit.h>

#include <atomic>

namespace XOS::Platform::Internal {
namespace {

// Worker reads use the revision published on the main thread and share a queued refresh.
std::atomic<NSInteger> clipboardRevision{-1};
std::atomic<bool>      refreshPending{false};

/**
 * @brief Owns a worker's change relay and the UIKit notification tokens that feed it.
 */
struct ClipboardObservation {
    std::shared_ptr<void> listener_;
    FoundationObservation notifications_;
};

/**
 * @brief Refreshes the cached general pasteboard revision on the UIKit thread.
 * @return A revision, or a negative sentinel if the pasteboard is unavailable.
 */
NSInteger UpdateRevision() {
    UIPasteboard* clipboard = UIPasteboard.generalPasteboard;
    const auto    revision  = clipboard ? clipboard.changeCount : -1;
    if (clipboardRevision.exchange(revision) != revision) {
        PublishStatusSignal(StatusTopic::CLIPBOARD);
    }
    return revision;
}

/**
 * @brief Queues one main-thread revision read for concurrent readers and observers.
 */
void RequestRevisionRefresh() {
    // Never wait for the main thread from an observation worker that it can cancel.
    if (!refreshPending.exchange(true)) {
        dispatch_async(dispatch_get_main_queue(), ^{
          refreshPending.store(false);
          UpdateRevision();
        });
    }
}

}  // namespace

/**
 * @brief Reads pasteboard change metadata without requesting any item contents.
 * @return The current revision or an error when UIKit has not provided it yet.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus() {
    @autoreleasepool {
        const bool mainThread = NSThread.isMainThread;
        if (!mainThread) {
            RequestRevisionRefresh();
        }
        const auto revision = mainThread ? UpdateRevision() : clipboardRevision.load();
        if (revision < 0) {
            return Unavailable("The UIKit pasteboard revision is not available yet");
        }
        return ClipboardStatus{static_cast<std::uint64_t>(revision)};
    }
}

/**
 * @brief Reads the first plain-text value on the UIKit main thread.
 * @return Bounded UTF-8 text, no plain text, or an access error.
 */
Result<std::optional<std::string>> ReadNativeClipboardText() {
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "Read the UIKit clipboard on the main thread"};
        }
        UIPasteboard* clipboard = UIPasteboard.generalPasteboard;
        if (!clipboard ||
            UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
            return Unavailable("The UIKit clipboard requires an active application");
        }
        // Check the advertised type before asking UIKit for clipboard contents.
        if (!clipboard.hasStrings) {
            return std::nullopt;
        }
        NSString* text = clipboard.string;
        if (!text || [text lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > kClipboardTextLimit) {
            return Unavailable(
                "The UIKit clipboard did not provide readable plain text within 64 KiB");
        }
        NSData* bytes = [text dataUsingEncoding:NSUTF8StringEncoding];
        if (!bytes) {
            return Unavailable("UIKit could not encode clipboard text as UTF-8");
        }
        return bytes.length ? std::string(static_cast<const char*>(bytes.bytes), bytes.length)
                            : std::string{};
    }
}

/**
 * @brief Writes validated text to the general pasteboard on the UIKit main thread.
 * @param text Bounded UTF-8 text to publish.
 * @return Success after publication or an error when UIKit is unavailable.
 */
ActionResult WriteNativeClipboardText(std::string_view text) {
    @autoreleasepool {
        if (!NSThread.isMainThread) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "Write the UIKit clipboard on the main thread"};
        }
        UIPasteboard* clipboard = UIPasteboard.generalPasteboard;
        NSString*     value     = text.empty() ? @"" : AppleString(text);
        if (!clipboard || !value ||
            UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
            return Unavailable("The UIKit clipboard requires an active application");
        }
        clipboard.string = value;
        return std::monostate{};
    }
}

/**
 * @brief Wakes the worker after UIKit reports a change or the application regains focus.
 * @param signal Worker wake callback.
 * @return Owning Foundation registration for the clipboard topic.
 */
NativeObservation ObserveNativeClipboard(SignalStatus signal) {
    @autoreleasepool {
        const SignalStatus refresh     = [](StatusSignal) { RequestRevisionRefresh(); };
        auto               observation = std::make_shared<ClipboardObservation>();
        observation->listener_ = ListenForStatusSignals(StatusTopic::CLIPBOARD, std::move(signal));
        auto&      notifications = observation->notifications_;
        const bool changed       = notifications.Add(UIPasteboardChangedNotification, nil, refresh);
        const bool removed       = notifications.Add(UIPasteboardRemovedNotification, nil, refresh);
        const bool resumed =
            notifications.Add(UIApplicationDidBecomeActiveNotification, nil, refresh);
        if (!changed && !removed && !resumed) {
            return {};
        }
        RequestRevisionRefresh();
        const auto source = changed && removed && resumed ? ObservationSource::NATIVE
                                                          : ObservationSource::NATIVE_AND_SAMPLED;
        return {source, std::move(observation)};
    }
}

}  // namespace XOS::Platform::Internal
