/**
 * @file platform-input-method-macos-tests.mm
 * @brief Compares the installed backend with macOS Text Input Sources and actual notifications.
 */

#include "../../components/platform/adapter.h"

#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <chrono>
#include <future>
#include <iostream>
#include <mutex>
#include <stdexcept>

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;

/**
 * @brief Retains the original user selection until the native test finishes.
 */
struct OriginalSource {
    TISInputSourceRef source_  = TISCopyCurrentKeyboardInputSource();
    bool              changed_ = false;

    /**
     * @brief Restores the original source even when the test assertion fails.
     */
    ~OriginalSource() {
        if (source_) {
            if (changed_) {
                TISSelectInputSource(source_);
            }
            CFRelease(source_);
        }
    }
};

/**
 * @brief Fails with a description of the native contract that did not hold.
 * @param condition Assertion to verify.
 * @param message Explanation of the expected result.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Registers a Carbon shortcut from a worker while the windowless main loop is pumping.
 */
void CheckBackgroundShortcut() {
    Require(
        !NSRunningApplication.currentApplication.active,
        "The shortcut probe must start without application focus");
    const auto           backend = CreateBackend();
    const GlobalShortcut shortcut{
        ShortcutKey::F11,
        ShortcutModifier::CONTROL | ShortcutModifier::SHIFT | ShortcutModifier::ALT |
            ShortcutModifier::META};
    auto started = std::async(
        std::launch::async, [&] { return backend->SubscribeGlobalShortcut(shortcut, [] {}); });
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    while (started.wait_for(0ms) != std::future_status::ready &&
           std::chrono::steady_clock::now() < deadline) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
    }
    Require(
        started.wait_for(0ms) == std::future_status::ready,
        "The background shortcut registration did not complete");
    auto result = started.get();
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error("Background shortcut registration failed: " + error->message_);
    }
    Require(
        !NSRunningApplication.currentApplication.active,
        "Shortcut registration brought the background application forward");
    auto&       registration = std::get<GlobalShortcutSubscription>(result);
    const auto  duplicate    = backend->SubscribeGlobalShortcut(shortcut, [] {});
    const auto* conflict     = std::get_if<Error>(&duplicate);
    Require(
        conflict && conflict->code_ == ErrorCode::CONFLICT,
        "The windowless worker did not reserve the system shortcut");
    registration.Cancel();
    auto replacement = backend->SubscribeGlobalShortcut(shortcut, [] {});
    Require(
        std::holds_alternative<GlobalShortcutSubscription>(replacement),
        "The windowless shortcut still held its native registration after cancellation");
    Require(
        std::get<GlobalShortcutSubscription>(replacement).CancelAndWait(1s),
        "The replacement shortcut did not complete backend cleanup within the deadline");
}

/**
 * @brief Gets an input source property directly from the system for comparison.
 * @param source Native input method or keyboard layout.
 * @param key Text Input Sources property identifier.
 * @return UTF-8 property or an empty string.
 */
std::string ReadProperty(TISInputSourceRef source, CFStringRef key) {
    auto* value = (__bridge NSString*)TISGetInputSourceProperty(source, key);
    return value.UTF8String ? value.UTF8String : "";
}

/**
 * @brief Reads the expected identifier, mode and display name without using the backend.
 * @param source Native input source to check.
 * @return Expected portable snapshot.
 */
InputMethodStatus Expected(TISInputSourceRef source) {
    return {
        ReadProperty(source, kTISPropertyInputSourceID),
        ReadProperty(source, kTISPropertyInputModeID),
        ReadProperty(source, kTISPropertyLocalizedName)};
}

/**
 * @brief Checks the exact native input source snapshot and optionally changes the active source.
 * @param switchSource True to temporarily select a different enabled input source.
 */
void RunInputMethodTest(bool switchSource) {
    const auto     backend = CreateBackend();
    OriginalSource original;
    Require(original.source_ != nullptr, "TIS did not report an active input source");
    const auto expected = Expected(original.source_);
    Require(
        !expected.id_.empty() && backend->GetInputMethod() == Result<InputMethodStatus>(expected),
        "Input method read disagreed with TIS");
    const auto capability = backend->Query(StatusTopic::INPUT_METHOD, StatusOperation::SUBSCRIBE);
    Require(
        capability.availability_ == Availability::AVAILABLE &&
            capability.observation_ == ObservationSource::NATIVE_AND_SAMPLED,
        "Input method subscription capability disagreed with the active TIS session");

    std::mutex               mutex;
    std::vector<StatusEvent> events;
    auto                     watch   = std::get<StatusSubscription>(backend->SubscribeInputMethod(
        [&](const StatusEvent& event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
        },
        {.interval_ = std::chrono::milliseconds::max()}));
    const auto               eventAt = [&](std::size_t index) {
        const auto deadline = std::chrono::steady_clock::now() + 4s;
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard lock(mutex);
                if (events.size() > index) {
                    return events.at(index);
                }
            }
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
        }
        throw std::runtime_error("The macOS input method callback did not arrive");
    };
    const auto check = [&](const StatusEvent&       event,
                           std::uint64_t            sequence,
                           const InputMethodStatus& value,
                           const StatusEvent*       previous) {
        const auto current = Result<StatusValue>(StatusValue(value));
        const auto old     = previous ? std::optional(previous->current_) : std::nullopt;
        Require(
            event.sequence_ == sequence && event.source_ == ObservationSource::NATIVE_AND_SAMPLED &&
                event.topic_ == StatusTopic::INPUT_METHOD && event.current_ == current &&
                event.previous_ == old &&
                event.reason_ ==
                    (previous ? StatusEventReason::CHANGED : StatusEventReason::INITIAL),
            "Input method callback contained the wrong source identity, mode or previous value");
    };
    const auto initial = eventAt(0);
    check(initial, 1, expected, nullptr);
    if (!switchSource) {
        Require(watch.CancelAndWait(1s), "Input method observer did not drain");
        return;
    }

    NSDictionary* filter = @{
        (__bridge NSString*)
        kTISPropertyInputSourceCategory : (__bridge NSString*)kTISCategoryKeyboardInputSource,
        (__bridge NSString*)kTISPropertyInputSourceIsSelectCapable : @YES,
        (__bridge NSString*)kTISPropertyInputSourceIsEnabled : @YES
    };
    NSArray* enabled =
        CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)filter, false));
    TISInputSourceRef candidate = nullptr;
    for (id item in enabled) {
        const auto source = (__bridge TISInputSourceRef)item;
        const auto value  = Expected(source);
        if (!value.id_.empty() &&
            (value.id_ != expected.id_ || value.mode_id_ != expected.mode_id_)) {
            candidate = source;
            break;
        }
    }
    Require(
        candidate != nullptr,
        "A second enabled macOS input source is required for the switch test");

    original.changed_ = true;
    Require(
        TISSelectInputSource(candidate) == noErr,
        "Could not select the alternate macOS input source");
    const auto changed = eventAt(1);
    check(changed, 2, Expected(candidate), &initial);
    Require(
        TISSelectInputSource(original.source_) == noErr,
        "Could not restore the original macOS input source");
    original.changed_ = false;
    check(eventAt(2), 3, expected, &changed);
    Require(watch.CancelAndWait(1s), "Input method observer did not cancel after switching");
    std::cout << "macOS input method selection and native callbacks passed\n";
}

}  // namespace

/**
 * @brief Starts the main-thread macOS integration test.
 * @param argc Number of arguments.
 * @param argv Optional --switch or --background-shortcut to select a native test.
 * @return Zero on success or nonzero when any native assertion fails.
 */
int main(int argc, char** argv) {
    @autoreleasepool {
        try {
            const std::string_view mode = argc == 2 ? argv[1] : "";
            if (mode == "--background-shortcut") {
                CheckBackgroundShortcut();
            } else {
                RunInputMethodTest(mode == "--switch");
            }
            return 0;
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
}
