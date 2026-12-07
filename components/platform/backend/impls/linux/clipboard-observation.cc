/**
 * @file clipboard-observation.cc
 * @brief Watches clipboard ownership through XFixes without reading the selection payload.
 */

#include "clipboard-observation.h"
#include "x11-display.h"

#if __has_include(<xcb/xcb.h>) && __has_include(<xcb/xfixes.h>)
#define NXR_PLATFORM_HAS_X11_CLIPBOARD
#include <xcb/xcb.h>
#include <xcb/xfixes.h>

#include <dlfcn.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#endif

namespace XOS::Platform::Internal {
#ifdef NXR_PLATFORM_HAS_X11_CLIPBOARD
namespace {

/**
 * @brief Resolves XCB and XFixes functions without adding a load-time desktop dependency.
 */
struct ClipboardXcbApi {
    /**
     * @brief Looks up an optional function or data symbol.
     * @param library Process-lifetime library handle, possibly null.
     * @param name Native symbol to resolve.
     * @return Typed symbol or null when unavailable.
     */
    template <class T>
    static T Resolve(void* library, const char* name) {
        return library ? reinterpret_cast<T>(dlsym(library, name)) : nullptr;
    }

    // XCB reads selection metadata. XFixes registers changes on a local X connection.
    void* xcb_    = dlopen("libxcb.so.1", RTLD_LOCAL | RTLD_NOW);
    void* xfixes_ = dlopen("libxcb-xfixes.so.0", RTLD_LOCAL | RTLD_NOW);
#define NXR_CLIPBOARD_XCB(field, library, name) \
    decltype(&name) field = Resolve<decltype(&name)>(library, #name)
    NXR_CLIPBOARD_XCB(connect_, xcb_, xcb_connect);
    NXR_CLIPBOARD_XCB(disconnect_, xcb_, xcb_disconnect);
    NXR_CLIPBOARD_XCB(error_, xcb_, xcb_connection_has_error);
    NXR_CLIPBOARD_XCB(setup_, xcb_, xcb_get_setup);
    NXR_CLIPBOARD_XCB(roots_, xcb_, xcb_setup_roots_iterator);
    NXR_CLIPBOARD_XCB(next_, xcb_, xcb_screen_next);
    NXR_CLIPBOARD_XCB(intern_, xcb_, xcb_intern_atom);
    NXR_CLIPBOARD_XCB(atom_, xcb_, xcb_intern_atom_reply);
    NXR_CLIPBOARD_XCB(owner_, xcb_, xcb_get_selection_owner);
    NXR_CLIPBOARD_XCB(owner_reply_, xcb_, xcb_get_selection_owner_reply);
    NXR_CLIPBOARD_XCB(extension_, xcb_, xcb_get_extension_data);
    NXR_CLIPBOARD_XCB(fd_, xcb_, xcb_get_file_descriptor);
    NXR_CLIPBOARD_XCB(event_, xcb_, xcb_poll_for_event);
    NXR_CLIPBOARD_XCB(check_, xcb_, xcb_request_check);
    NXR_CLIPBOARD_XCB(version_, xfixes_, xcb_xfixes_query_version);
    NXR_CLIPBOARD_XCB(version_reply_, xfixes_, xcb_xfixes_query_version_reply);
    NXR_CLIPBOARD_XCB(select_, xfixes_, xcb_xfixes_select_selection_input_checked);
#undef NXR_CLIPBOARD_XCB
    xcb_extension_t* extension_id_ = Resolve<xcb_extension_t*>(xfixes_, "xcb_xfixes_id");

    /**
     * @brief Checks that XCB can obtain the clipboard selection owner.
     * @return True when the core X11 metadata symbols are loaded.
     */
    bool CanRead() const {
        return connect_ && disconnect_ && error_ && setup_ && roots_ && next_ && intern_ && atom_ &&
               owner_ && owner_reply_;
    }

    /**
     * @brief Checks that XCB can register for XFixes selection events.
     * @return True when both the metadata reader and the native observer symbols are loaded.
     */
    bool CanObserve() const {
        return CanRead() && extension_ && fd_ && event_ && check_ && version_ && version_reply_ &&
               select_ && extension_id_;
    }
};

/**
 * @brief Keeps dynamically loaded XCB entry points valid for all active subscriptions.
 * @return Process-lifetime XCB function table.
 */
const ClipboardXcbApi& ClipboardXcb() {
    static const auto* api = new ClipboardXcbApi;
    return *api;
}

/**
 * @brief Owns a local X connection and optionally shares one notification worker among subscribers.
 */
class X11ClipboardWatch final {
public:

    /**
     * @brief Shuts down the watcher before closing its X11 connection.
     */
    ~X11ClipboardWatch() {
        if (worker_.joinable()) {
            const std::uint64_t stop = 1;
            while (write(stop_, &stop, sizeof(stop)) < 0 && errno == EINTR) {
            }
            worker_.join();
        }
        if (stop_ >= 0) {
            close(stop_);
        }
        if (connection_) {
            ClipboardXcb().disconnect_(connection_);
        }
    }

    /**
     * @brief Opens the configured local X display and resolves the CLIPBOARD selection.
     * @return True when selection metadata can be queried.
     */
    bool Connect() {
        const auto& api    = ClipboardXcb();
        int         screen = 0;
        connection_        = api.connect_(nullptr, &screen);
        if (!connection_ || api.error_(connection_)) {
            return false;
        }
        auto root = api.roots_(api.setup_(connection_));
        for (; root.rem && screen > 0; --screen) {
            api.next_(&root);
        }
        if (!root.rem || !root.data) {
            return false;
        }
        root_                       = root.data->root;
        constexpr char kSelection[] = "CLIPBOARD";
        const auto     cookie = api.intern_(connection_, 0, sizeof(kSelection) - 1, kSelection);
        std::unique_ptr<xcb_intern_atom_reply_t, decltype(&std::free)> reply(
            api.atom_(connection_, cookie, nullptr), std::free);
        selection_ = reply ? reply->atom : XCB_ATOM_NONE;
        return selection_ != XCB_ATOM_NONE;
    }

    /**
     * @brief Reads the window that currently owns the clipboard selection.
     * @return Window ID, including zero for no owner, or an empty value on X11 failure.
     */
    std::optional<xcb_window_t> SelectionOwner() const {
        const auto& api    = ClipboardXcb();
        const auto  cookie = api.owner_(connection_, selection_);
        std::unique_ptr<xcb_get_selection_owner_reply_t, decltype(&std::free)> reply(
            api.owner_reply_(connection_, cookie, nullptr), std::free);
        return reply ? std::optional<xcb_window_t>(reply->owner) : std::nullopt;
    }

    /**
     * @brief Selects XFixes notifications before starting the interruptible worker.
     * @return True when the server accepted the selection registration.
     */
    bool Start() {
        const auto& api       = ClipboardXcb();
        const auto* extension = api.extension_(connection_, api.extension_id_);
        if (!extension || !extension->present) {
            return false;
        }
        const auto version = api.version_(connection_, 2, 0);
        std::unique_ptr<xcb_xfixes_query_version_reply_t, decltype(&std::free)> reply(
            api.version_reply_(connection_, version, nullptr), std::free);
        if (!reply || reply->major_version < 1) {
            return false;
        }
        constexpr auto kSelectionChanges =
            XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
            XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
            XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE;
        const auto request = api.select_(connection_, root_, selection_, kSelectionChanges);
        std::unique_ptr<xcb_generic_error_t, decltype(&std::free)> error(
            api.check_(connection_, request), std::free);
        if (error || api.error_(connection_)) {
            return false;
        }
        event_type_ = extension->first_event + XCB_XFIXES_SELECTION_NOTIFY;
        fd_         = api.fd_(connection_);
        stop_       = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (fd_ < 0 || stop_ < 0) {
            return false;
        }
        AdvanceLinuxClipboardRevision();
        active_ = true;
        worker_ = std::thread([this] { Run(); });
        return true;
    }

    /**
     * @brief Checks whether the shared X connection is still delivering notifications.
     * @return True until the X server connection fails.
     */
    bool Active() const {
        return active_.load();
    }

    /**
     * @brief Attaches one portable worker to this X11 connection.
     * @param signal Native signal callback scoped to the portable worker registration.
     * @return Owning listener token or null when the shared source has disconnected.
     */
    std::shared_ptr<SignalStatus> Add(SignalStatus signal) {
        auto            listener = std::make_shared<SignalStatus>(std::move(signal));
        std::lock_guard lock(mutex_);
        if (!active_) {
            return {};
        }
        std::erase_if(listeners_, [](const auto& item) { return item.expired(); });
        listeners_.push_back(listener);
        return listener;
    }

private:

    /**
     * @brief Wakes the workers that are attached to this native connection.
     * @param signal Reason for waking the portable status workers.
     */
    void Notify(StatusSignal signal) {
        std::lock_guard lock(mutex_);
        for (const auto& item : listeners_) {
            if (const auto listener = item.lock()) {
                (*listener)(signal);
            }
        }
    }

    /**
     * @brief Handles queued XFixes events and monitors the connection and stop descriptor.
     */
    void Run() {
        const auto&           api = ClipboardXcb();
        std::array<pollfd, 2> pollSet{
            {{stop_, POLLIN, 0}, {fd_, POLLIN, 0}}
        };
        for (;;) {
            // Checked XCB requests may have already moved events into the connection's queue.
            unsigned events = 0;
            for (; events < 64; ++events) {
                std::unique_ptr<xcb_generic_event_t, decltype(&std::free)> event(
                    api.event_(connection_), std::free);
                if (!event) {
                    break;
                }
                if (event->response_type == event_type_ &&
                    reinterpret_cast<const xcb_xfixes_selection_notify_event_t*>(event.get())
                            ->selection == selection_) {
                    AdvanceLinuxClipboardRevision();
                    Notify(StatusSignal::REFRESH);
                }
            }
            // xcb_poll_for_event can close the connection descriptor on failure.
            const bool disconnected = api.error_(connection_);
            const auto ready =
                disconnected ? 0 : poll(pollSet.data(), pollSet.size(), events == 64 ? 0 : -1);
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (!disconnected && pollSet[0].revents) {
                return;
            }
            if (disconnected || ready < 0 || api.error_(connection_) ||
                (pollSet[1].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                active_ = false;
                Notify(StatusSignal::SOURCE_LOST);
                return;
            }
        }
    }

    // The connection identifies the screen and selection. The worker owns event reads after Start.
    xcb_connection_t* connection_ = nullptr;
    xcb_window_t      root_       = XCB_WINDOW_NONE;
    xcb_atom_t        selection_  = XCB_ATOM_NONE;
    std::uint8_t      event_type_ = 0;
    int               fd_         = -1;
    int               stop_       = -1;
    std::thread       worker_;
    std::atomic<bool> active_{false};
    // Listener lifetimes are scoped to this particular connection.
    std::mutex                               mutex_;
    std::vector<std::weak_ptr<SignalStatus>> listeners_;
};

// Only subscriptions keep the XFixes connection alive.
std::mutex                       clipboardWatchMutex;
std::weak_ptr<X11ClipboardWatch> clipboardWatch;

}  // namespace
#endif

/**
 * @brief Estimates Linux clipboard notification availability without reading clipboard data.
 * @return True when a local XFixes observer can be attempted.
 */
bool HasLinuxClipboardObservation() {
#ifdef NXR_PLATFORM_HAS_X11_CLIPBOARD
    return HasLocalX11() && ClipboardXcb().CanObserve();
#else
    return false;
#endif
}

/**
 * @brief Reads the XFixes revision or samples X11 selection ownership.
 * @return An opaque revision for a usable X display, or an empty value.
 */
std::optional<ClipboardStatus> ReadX11ClipboardStatus() {
#ifdef NXR_PLATFORM_HAS_X11_CLIPBOARD
    if (!HasLocalX11() || !ClipboardXcb().CanRead()) {
        return std::nullopt;
    }
    {
        std::lock_guard lock(clipboardWatchMutex);
        if (const auto watch = clipboardWatch.lock(); watch && watch->Active()) {
            return LinuxClipboardRevision();
        }
    }
    X11ClipboardWatch probe;
    const auto        owner = probe.Connect() ? probe.SelectionOwner() : std::nullopt;
    if (!owner) {
        return std::nullopt;
    }
    static std::mutex                  mutex;
    static std::optional<xcb_window_t> previousOwner;
    std::lock_guard                    lock(mutex);
    if (previousOwner != owner) {
        previousOwner = owner;
        return AdvanceLinuxClipboardRevision();
    }
    return LinuxClipboardRevision();
#else
    return std::nullopt;
#endif
}

/**
 * @brief Shares native selection notifications with one clipboard subscription.
 * @param signal Callback for changes or loss of this native connection.
 * @return A native registration or an empty token for sampling fallback.
 */
NativeObservation ObserveNativeClipboard([[maybe_unused]] SignalStatus signal) {
#ifdef NXR_PLATFORM_HAS_X11_CLIPBOARD
    if (!HasLinuxClipboardObservation()) {
        return {};
    }
    std::lock_guard lock(clipboardWatchMutex);
    auto            watch = clipboardWatch.lock();
    if (!watch || !watch->Active()) {
        watch = std::make_shared<X11ClipboardWatch>();
        if (!watch->Connect() || !watch->Start()) {
            return {};
        }
        clipboardWatch = watch;
    }
    auto listener = watch->Add(std::move(signal));
    if (!listener) {
        return {};
    }
    auto lifetime = std::make_shared<
        std::pair<std::shared_ptr<X11ClipboardWatch>, std::shared_ptr<SignalStatus>>>(
        std::move(watch), std::move(listener));
    return {ObservationSource::NATIVE, std::move(lifetime)};
#else
    return {};
#endif
}

}  // namespace XOS::Platform::Internal
