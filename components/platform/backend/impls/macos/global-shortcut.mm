/**
 * @file global-shortcut.mm
 * @brief Registers exact system-wide key combinations with the macOS event dispatcher.
 */

#include "../../desktop-internal.h"
#include "../../backend-internal.h"

#import <Carbon/Carbon.h>
#import <Foundation/Foundation.h>

#include <array>
#include <chrono>
#include <future>

namespace XOS::Platform::Internal {
namespace {

using ShortcutTarget = std::pair<EventHotKeyID, ShortcutCallback>;

/**
 * @brief Maps the portable key order to macOS virtual key codes.
 */
constexpr std::array<UInt32, 62> kVirtualKeys{
    kVK_ANSI_A,    kVK_ANSI_B,     kVK_ANSI_C,  kVK_ANSI_D,    kVK_ANSI_E, kVK_ANSI_F,
    kVK_ANSI_G,    kVK_ANSI_H,     kVK_ANSI_I,  kVK_ANSI_J,    kVK_ANSI_K, kVK_ANSI_L,
    kVK_ANSI_M,    kVK_ANSI_N,     kVK_ANSI_O,  kVK_ANSI_P,    kVK_ANSI_Q, kVK_ANSI_R,
    kVK_ANSI_S,    kVK_ANSI_T,     kVK_ANSI_U,  kVK_ANSI_V,    kVK_ANSI_W, kVK_ANSI_X,
    kVK_ANSI_Y,    kVK_ANSI_Z,     kVK_ANSI_0,  kVK_ANSI_1,    kVK_ANSI_2, kVK_ANSI_3,
    kVK_ANSI_4,    kVK_ANSI_5,     kVK_ANSI_6,  kVK_ANSI_7,    kVK_ANSI_8, kVK_ANSI_9,
    kVK_F1,        kVK_F2,         kVK_F3,      kVK_F4,        kVK_F5,     kVK_F6,
    kVK_F7,        kVK_F8,         kVK_F9,      kVK_F10,       kVK_F11,    kVK_F12,
    kVK_Space,     kVK_Return,     kVK_Tab,     kVK_Escape,    kVK_Delete, kVK_ForwardDelete,
    kVK_LeftArrow, kVK_RightArrow, kVK_UpArrow, kVK_DownArrow, kVK_Home,   kVK_End,
    kVK_PageUp,    kVK_PageDown};
static_assert(kVirtualKeys.size() == static_cast<std::size_t>(ShortcutKey::PAGE_DOWN) + 1);

/**
 * @brief Identifies this backend's Carbon hot key events.
 */
constexpr OSType kShortcutSignature = 0x4E585253;  // NXRS

/**
 * @brief Removes the native event resources while their callback target still exists.
 * @param registration Carbon hot key registration.
 * @param handler Carbon application handler.
 */
void UnregisterMacShortcut(EventHotKeyRef registration, EventHandlerRef handler) {
    if (registration) {
        UnregisterEventHotKey(registration);
    }
    if (handler) {
        RemoveEventHandler(handler);
    }
}

/**
 * @brief Owns one Carbon shortcut and a stable user-data target on the main run loop.
 */
struct MacShortcutRegistration {
    // These references identify the shortcut, its handler and the handler's borrowed user data.
    EventHotKeyRef                  registration_ = nullptr;
    EventHandlerRef                 handler_      = nullptr;
    std::shared_ptr<ShortcutTarget> target_;

    /**
     * @brief Releases Carbon resources on the same thread used to register.
     */
    ~MacShortcutRegistration() {
        if (NSThread.isMainThread) {
            UnregisterMacShortcut(registration_, handler_);
        } else {
            const auto registration = registration_;
            const auto handler      = handler_;
            const auto target       = target_;
            dispatch_async(dispatch_get_main_queue(), ^{
              (void)target;  // Carbon borrows this context until its handler is removed.
              UnregisterMacShortcut(registration, handler);
            });
        }
    }
};

/**
 * @brief Forwards only events issued for this exact registration.
 * @param event Event received from the application dispatcher.
 * @param context Borrowed ShortcutTarget from the owning registration.
 * @return Whether this handler processed the event.
 */
OSStatus ReceiveShortcut(EventHandlerCallRef, EventRef event, void* context) {
    EventHotKeyID id{};
    if (GetEventParameter(
            event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof(id), nullptr, &id) !=
        noErr) {
        return eventNotHandledErr;
    }
    const auto& target = *static_cast<const ShortcutTarget*>(context);
    if (id.signature != target.first.signature || id.id != target.first.id) {
        return eventNotHandledErr;
    }
    target.second();
    return noErr;
}

/**
 * @brief Registers one combination on the main application event target.
 * @param shortcut Exact combination.
 * @param signal Thread-safe worker wake callback.
 * @return The owning native token or a registration error.
 */
Result<std::shared_ptr<void>> RegisterOnMainThread(
    GlobalShortcut   shortcut,
    ShortcutCallback signal) {
    UInt32 modifiers = 0;
    if (HasModifier(shortcut.modifiers_, ShortcutModifier::SHIFT)) {
        modifiers |= shiftKey;
    }
    if (HasModifier(shortcut.modifiers_, ShortcutModifier::CONTROL)) {
        modifiers |= controlKey;
    }
    if (HasModifier(shortcut.modifiers_, ShortcutModifier::ALT)) {
        modifiers |= optionKey;
    }
    if (HasModifier(shortcut.modifiers_, ShortcutModifier::META)) {
        modifiers |= cmdKey;
    }

    // Carbon requires registration and handler setup to run on the application thread.
    static UInt32       nextId = 0;
    const EventHotKeyID id{kShortcutSignature, ++nextId};
    auto                watch  = std::make_shared<MacShortcutRegistration>();
    const auto          target = GetApplicationEventTarget();
    const auto          status = RegisterEventHotKey(
        kVirtualKeys[static_cast<std::size_t>(shortcut.key_)],
        modifiers,
        id,
        target,
        kEventHotKeyExclusive,
        &watch->registration_);
    if (status != noErr) {
        if (status == eventHotKeyExistsErr) {
            return Error{ErrorCode::CONFLICT, "The global shortcut is already registered"};
        }
        return Error{ErrorCode::UNAVAILABLE, "macOS rejected the global shortcut"};
    }
    watch->target_ = std::make_shared<ShortcutTarget>(id, std::move(signal));
    const EventTypeSpec event{kEventClassKeyboard, kEventHotKeyPressed};
    if (InstallEventHandler(
            target, ReceiveShortcut, 1, &event, watch->target_.get(), &watch->handler_) != noErr) {
        return Error{ErrorCode::SYSTEM_ERROR, "Unable to install the macOS shortcut handler"};
    }
    return std::shared_ptr<void>(std::move(watch));
}

}  // namespace

/**
 * @brief Checks whether the current system can register a global shortcut.
 * @return Availability of the service in the current session.
 */
Availability QueryNativeGlobalShortcut() {
    return Availability::AVAILABLE;
}

/**
 * @brief Registers a system shortcut without requiring a focused application or main-thread caller.
 * @param shortcut Exact combination to register.
 * @param signal Worker callback invoked on activation.
 * @return A native token or a registration error, including when the main run loop is blocked.
 */
Result<std::shared_ptr<void>> RegisterNativeGlobalShortcut(
    GlobalShortcut   shortcut,
    ShortcutCallback signal) {
    if (NSThread.isMainThread) {
        return RegisterOnMainThread(shortcut, std::move(signal));
    }
    auto completion = std::make_shared<std::promise<Result<std::shared_ptr<void>>>>();
    auto ready = completion->get_future();
    const auto request = dispatch_block_create(dispatch_block_flags_t{}, ^{
      try {
          completion->set_value(RegisterOnMainThread(shortcut, signal));
      } catch (...) {
          completion->set_exception(std::current_exception());
      }
    });
    dispatch_async(dispatch_get_main_queue(), request);
    if (ready.wait_for(std::chrono::seconds(1)) != std::future_status::ready) {
        // If registration has already begun, its unclaimed result owns and removes the hotkey.
        dispatch_block_cancel(request);
        return Unavailable("The main run loop did not service the macOS shortcut registration");
    }
    return ready.get();
}

}  // namespace XOS::Platform::Internal
