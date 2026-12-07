/**
 * @file global-shortcut.cc
 * @brief Registers exact X11 key grabs through a private local XCB connection.
 */

#include "../../desktop-internal.h"
#include "../../backend-internal.h"
#include "x11-display.h"

#if __has_include(<xcb/xcb.h>) && __has_include(<X11/keysym.h>)
#define NXR_PLATFORM_HAS_XCB_SHORTCUT
#include <X11/keysym.h>
#include <xcb/xcb.h>

#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdlib>
#include <thread>
#endif

namespace XOS::Platform::Internal {

#ifdef NXR_PLATFORM_HAS_XCB_SHORTCUT
namespace {

/**
 * @brief Resolves the XCB operations used by a local X11 shortcut without a load-time dependency.
 */
struct XcbShortcutApi {
    // Keep the library loaded while any desktop worker can enter XCB.
    void* library_ = dlopen("libxcb.so.1", RTLD_NOW | RTLD_LOCAL);

    /**
     * @brief Resolves one symbol from the optional library.
     * @param name XCB function name.
     * @return The callable symbol or null when unavailable.
     */
    template <class T>
    T Load(const char* name) const {
        return library_ ? reinterpret_cast<T>(dlsym(library_, name)) : nullptr;
    }

    decltype(&xcb_connect)              connect_    = Load<decltype(connect_)>("xcb_connect");
    decltype(&xcb_disconnect)           disconnect_ = Load<decltype(disconnect_)>("xcb_disconnect");
    decltype(&xcb_connection_has_error) error_ = Load<decltype(error_)>("xcb_connection_has_error");
    decltype(&xcb_get_setup)            setup_ = Load<decltype(setup_)>("xcb_get_setup");
    decltype(&xcb_setup_roots_iterator) roots_ = Load<decltype(roots_)>("xcb_setup_roots_iterator");
    decltype(&xcb_screen_next)          next_  = Load<decltype(next_)>("xcb_screen_next");
    decltype(&xcb_get_keyboard_mapping) keys_  = Load<decltype(keys_)>("xcb_get_keyboard_mapping");
    decltype(&xcb_get_keyboard_mapping_reply) keys_reply_ =
        Load<decltype(keys_reply_)>("xcb_get_keyboard_mapping_reply");
    decltype(&xcb_get_keyboard_mapping_keysyms) symbols_ =
        Load<decltype(symbols_)>("xcb_get_keyboard_mapping_keysyms");
    decltype(&xcb_get_modifier_mapping) modifiers_ =
        Load<decltype(modifiers_)>("xcb_get_modifier_mapping");
    decltype(&xcb_get_modifier_mapping_reply) modifiers_reply_ =
        Load<decltype(modifiers_reply_)>("xcb_get_modifier_mapping_reply");
    decltype(&xcb_get_modifier_mapping_keycodes) modifier_codes_ =
        Load<decltype(modifier_codes_)>("xcb_get_modifier_mapping_keycodes");
    decltype(&xcb_grab_key_checked)    grab_  = Load<decltype(grab_)>("xcb_grab_key_checked");
    decltype(&xcb_request_check)       check_ = Load<decltype(check_)>("xcb_request_check");
    decltype(&xcb_get_file_descriptor) fd_    = Load<decltype(fd_)>("xcb_get_file_descriptor");
    decltype(&xcb_poll_for_event)      event_ = Load<decltype(event_)>("xcb_poll_for_event");

    /**
     * @brief Checks the symbol set before attempting a registration.
     * @return True when the complete required API is available.
     */
    bool Available() const {
        return connect_ && disconnect_ && error_ && setup_ && roots_ && next_ && keys_ &&
               keys_reply_ && symbols_ && modifiers_ && modifiers_reply_ && modifier_codes_ &&
               grab_ && check_ && fd_ && event_;
    }
};

/**
 * @brief Provides the process-lifetime native entry points.
 * @return The loaded XCB operations.
 */
const XcbShortcutApi& XcbApi() {
    static const auto* api = new XcbShortcutApi;
    return *api;
}

/**
 * @brief Maps a portable key to its X11 keysym.
 * @param key Shortcut key to resolve.
 * @return The keysym, independent of the current keycode assignment.
 */
xcb_keysym_t ShortcutSymbol(ShortcutKey key) {
    if (key <= ShortcutKey::Z) {
        return XK_a + static_cast<xcb_keysym_t>(key);
    }
    if (key <= ShortcutKey::DIGIT_9) {
        return XK_0 + static_cast<xcb_keysym_t>(key) -
               static_cast<xcb_keysym_t>(ShortcutKey::DIGIT_0);
    }
    if (key <= ShortcutKey::F12) {
        return XK_F1 + static_cast<xcb_keysym_t>(key) - static_cast<xcb_keysym_t>(ShortcutKey::F1);
    }
    constexpr std::array<xcb_keysym_t, 14> kSpecialKeys{
        XK_space,
        XK_Return,
        XK_Tab,
        XK_Escape,
        XK_BackSpace,
        XK_Delete,
        XK_Left,
        XK_Right,
        XK_Up,
        XK_Down,
        XK_Home,
        XK_End,
        XK_Page_Up,
        XK_Page_Down};
    return kSpecialKeys
        [static_cast<std::size_t>(key) - static_cast<std::size_t>(ShortcutKey::SPACE)];
}

/**
 * @brief Owns the local X connection, passive grabs and interruptible event worker.
 */
class X11ShortcutRegistration final {
public:

    /**
     * @brief Grabs the combination on the current X11 root window.
     * @param shortcut Combination to match.
     * @param signal Callback used to wake the shared application worker.
     * @return Owning token or a failure from the X server.
     */
    static Result<std::shared_ptr<void>> Start(GlobalShortcut shortcut, ShortcutCallback signal) {
        const auto& api    = XcbApi();
        auto        watch  = std::make_shared<X11ShortcutRegistration>();
        int         screen = 0;
        watch->display_    = api.connect_(nullptr, &screen);
        if (!watch->display_ || api.error_(watch->display_) || watch->wake_ < 0) {
            return Unavailable("The local X11 shortcut service could not be opened");
        }
        const auto* setup = api.setup_(watch->display_);
        auto        roots = api.roots_(setup);
        while (screen-- > 0 && roots.rem) {
            api.next_(&roots);
        }
        if (!roots.rem || !watch->ResolveKeys(setup, shortcut)) {
            return Unavailable("The shortcut is not present in the current X11 keyboard mapping");
        }
        if (auto failure = watch->Grab(roots.data->root)) {
            return std::move(*failure);
        }
        watch->thread_ = std::thread(
            [instance = watch.get(), signal = std::move(signal)] { instance->Run(signal); });
        return std::shared_ptr<void>(std::move(watch));
    }

    /**
     * @brief Wakes the worker, then closes the X connection to release all grabs.
     */
    ~X11ShortcutRegistration() {
        if (thread_.joinable()) {
            const std::uint64_t value = 1;
            while (write(wake_, &value, sizeof(value)) < 0 && errno == EINTR) {
            }
            thread_.join();
        }
        if (display_) {
            XcbApi().disconnect_(display_);
        }
        if (wake_ >= 0) {
            close(wake_);
        }
    }

private:

    /**
     * @brief Resolves keycodes and modifier banks for the current keyboard mapping.
     * @param setup Keyboard bounds reported by the server.
     * @param shortcut Combination to resolve.
     * @return True when the requested keysym has a keycode.
     */
    bool ResolveKeys(const xcb_setup_t* setup, GlobalShortcut shortcut) {
        const auto&    api   = XcbApi();
        const unsigned first = setup->min_keycode;
        const unsigned count = setup->max_keycode - first + 1;
        std::unique_ptr<xcb_get_keyboard_mapping_reply_t, decltype(&std::free)> keys(
            api.keys_reply_(display_, api.keys_(display_, first, count), nullptr), std::free);
        if (!keys || !keys->keysyms_per_keycode) {
            return false;
        }
        const auto* symbols = api.symbols_(keys.get());
        const auto  rows    = keys->keysyms_per_keycode;
        const auto  has     = [&](unsigned key, xcb_keysym_t symbol) {
            if (key < first || key >= first + count) {
                return false;
            }
            const auto* begin = symbols + (key - first) * rows;
            return std::find(begin, begin + rows, symbol) != begin + rows;
        };
        for (unsigned key = first; key < first + count; ++key) {
            if (has(key, ShortcutSymbol(shortcut.key_))) {
                keys_.push_back(static_cast<xcb_keycode_t>(key));
            }
        }
        std::uint16_t alt  = XCB_MOD_MASK_1;
        std::uint16_t meta = XCB_MOD_MASK_4;
        std::unique_ptr<xcb_get_modifier_mapping_reply_t, decltype(&std::free)> modifierMap(
            api.modifiers_reply_(display_, api.modifiers_(display_), nullptr), std::free);
        if (modifierMap) {
            const auto* modifierKeys = api.modifier_codes_(modifierMap.get());
            const auto  width        = modifierMap->keycodes_per_modifier;
            for (unsigned bank = 0; bank < 8; ++bank) {
                const auto mask = static_cast<std::uint16_t>(1 << bank);
                for (unsigned slot = 0; slot < width; ++slot) {
                    const auto key = modifierKeys[bank * width + slot];
                    if (has(key, XK_Alt_L) || has(key, XK_Alt_R)) {
                        alt = mask;
                    }
                    if (has(key, XK_Super_L) || has(key, XK_Super_R)) {
                        meta = mask;
                    }
                    if (has(key, XK_Num_Lock) || has(key, XK_Scroll_Lock)) {
                        ignored_ |= mask;
                    }
                }
            }
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::SHIFT)) {
            modifiers_ |= XCB_MOD_MASK_SHIFT;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::CONTROL)) {
            modifiers_ |= XCB_MOD_MASK_CONTROL;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::ALT)) {
            modifiers_ |= alt;
        }
        if (HasModifier(shortcut.modifiers_, ShortcutModifier::META)) {
            modifiers_ |= meta;
        }
        ignored_ &= ~modifiers_;
        return !keys_.empty();
    }

    /**
     * @brief Registers the passive grab with each lock state accepted by the same shortcut.
     * @param root X11 root window for the current screen.
     * @return The first registration error, if any.
     */
    std::optional<Error> Grab(xcb_window_t root) {
        const auto& api = XcbApi();
        for (const auto key : keys_) {
            auto locks = ignored_;
            for (;;) {
                const auto request = api.grab_(
                    display_,
                    false,
                    root,
                    modifiers_ | locks,
                    key,
                    XCB_GRAB_MODE_ASYNC,
                    XCB_GRAB_MODE_ASYNC);
                std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
                    api.check_(display_, request), std::free);
                if (error) {
                    return Error{
                        error->error_code == XCB_ACCESS ? ErrorCode::CONFLICT
                                                        : ErrorCode::SYSTEM_ERROR,
                        "X11 rejected the global shortcut"};
                }
                if (!locks) {
                    break;
                }
                locks = (locks - 1) & ignored_;
            }
        }
        if (api.error_(display_)) {
            return Unavailable("The X11 shortcut connection closed");
        }
        return std::nullopt;
    }

    /**
     * @brief Waits for a matching X11 key press or the cancellation descriptor.
     * @param signal Worker wake callback.
     */
    void Run(const ShortcutCallback& signal) const {
        const auto&           api = XcbApi();
        std::array<pollfd, 2> ready{
            {{wake_, POLLIN, 0}, {api.fd_(display_), POLLIN, 0}}
        };
        for (;;) {
            // Checked requests can already have queued events before poll starts.
            while (auto* event = api.event_(display_)) {
                if (event->response_type == XCB_KEY_PRESS) {
                    const auto* key = reinterpret_cast<const xcb_key_press_event_t*>(event);
                    const bool  matches =
                        (key->state & 0xff & ~ignored_) == modifiers_ &&
                        std::find(keys_.begin(), keys_.end(), key->detail) != keys_.end();
                    if (matches) {
                        signal();
                    }
                }
                std::free(event);
            }
            if (api.error_(display_)) {
                return;
            }
            const auto polled = poll(ready.data(), ready.size(), -1);
            if (polled < 0 && errno == EINTR) {
                continue;
            }
            if (polled < 0 || ready[0].revents ||
                (ready[1].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                return;
            }
        }
    }

    // Close the connection after stopping the worker. Closing it releases all passive grabs.
    xcb_connection_t*          display_ = nullptr;
    int                        wake_    = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    std::vector<xcb_keycode_t> keys_;
    std::uint16_t              modifiers_ = 0;
    std::uint16_t              ignored_   = XCB_MOD_MASK_LOCK;
    std::thread                thread_;
};

}  // namespace
#endif

/**
 * @brief Checks whether the current system can register a global shortcut.
 * @return Availability of the service in the current session.
 */
Availability QueryNativeGlobalShortcut() {
#ifdef NXR_PLATFORM_HAS_XCB_SHORTCUT
    if (!HasWaylandSession() && XcbApi().Available()) {
        return HasLocalX11() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }
#endif
    return Availability::UNSUPPORTED;
}

/**
 * @brief Registers one combination with the operating system.
 * @param shortcut Exact combination.
 * @param signal Thread-safe worker wake callback.
 * @return The owning native token or a registration error.
 */
Result<std::shared_ptr<void>> RegisterNativeGlobalShortcut(
    GlobalShortcut   shortcut,
    ShortcutCallback signal) {
#ifdef NXR_PLATFORM_HAS_XCB_SHORTCUT
    if (!HasWaylandSession() && XcbApi().Available()) {
        if (!HasLocalX11()) {
            return Unavailable("Linux global shortcuts require a local X11 session");
        }
        return X11ShortcutRegistration::Start(shortcut, std::move(signal));
    }
#else
    (void)shortcut;
    (void)signal;
#endif
    return Unsupported();
}

}  // namespace XOS::Platform::Internal
