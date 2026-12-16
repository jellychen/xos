/**
 * @file tray-item.cc
 * @brief Publishes tray items through a local StatusNotifierWatcher.
 */

#include "../../desktop-internal.h"

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../backend-internal.h"
#include "session-bus.h"
#include "status-notifier-icon.h"
#include "status-notifier-menu.h"
#include "status-notifier-protocol.h"

#include <algorithm>
#include <future>
#include <limits>
#include <thread>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Maximum time to wait for a reply from the local tray service, in milliseconds.
 */
constexpr int kTrayRequestTimeout = 3000;

/**
 * @brief Maximum time to wait for each local capability probe, in milliseconds.
 */
constexpr int kTrayProbeTimeout = 700;

// Bound retries for both a replacement session bus and a watcher that is still initializing.
constexpr guint kFirstRetryDelay = 200;
constexpr guint kMaxRetryDelay   = 5000;

/**
 * @brief Owns the bus connection, exported objects and event loop for one tray item.
 */
class LinuxTrayRegistration final {
public:

    /**
     * @brief Exports a new item and waits for the current watcher to accept it.
     * @param options Tray icon, tooltip and actions.
     * @param signal Worker wake callback for item activation and menu selection.
     * @return Owning native token or the reason registration failed.
     */
    static Result<std::shared_ptr<void>> Start(
        const TrayItemOptions& options,
        TrayCallback           signal) {
        if (!g_utf8_validate(options.tooltip_.data(), options.tooltip_.size(), nullptr) ||
            options.menu_.size() >= static_cast<std::size_t>(std::numeric_limits<gint32>::max())) {
            return Error{
                ErrorCode::INVALID_ARGUMENT, "The tray requires UTF-8 text and valid menu IDs"};
        }
        for (const auto& item : options.menu_) {
            if (!g_utf8_validate(item.label_.data(), item.label_.size(), nullptr)) {
                return Error{ErrorCode::INVALID_ARGUMENT, "Tray menu labels must be valid UTF-8"};
            }
        }

        std::vector<NotifierVariant> frames;
        if (options.animation_) {
            auto encoded = EncodeStatusNotifierFrames(*options.animation_);
            if (const auto* error = std::get_if<Error>(&encoded)) {
                return *error;
            }
            frames = std::get<std::vector<NotifierVariant>>(std::move(encoded));
        } else {
            auto pixels = ReadStatusNotifierIcon(options.icon_);
            if (const auto* error = std::get_if<Error>(&pixels)) {
                return *error;
            }
            frames.push_back(std::get<NotifierVariant>(std::move(pixels)));
        }
        auto watch =
            std::make_shared<LinuxTrayRegistration>(options, std::move(signal), std::move(frames));
        auto ready     = watch->started_.get_future();
        watch->thread_ = std::thread([instance = watch.get()] { instance->Run(); });
        if (auto result = ready.get(); std::holds_alternative<Error>(result)) {
            return std::get<Error>(std::move(result));
        }
        return std::shared_ptr<void>(std::move(watch));
    }

    /**
     * @brief Stores immutable display data and initializes the private event loop.
     * @param options Tray icon, tooltip and actions.
     * @param signal Worker callback for native events.
     * @param frames Nonempty vector of cached status notifier variants.
     */
    LinuxTrayRegistration(
        const TrayItemOptions&       options,
        TrayCallback                 signal,
        std::vector<NotifierVariant> frames)
        : options_(options),
          signal_(std::move(signal)),
          frames_(std::move(frames)),
          context_(g_main_context_new(), g_main_context_unref),
          loop_(g_main_loop_new(context_.get(), false), g_main_loop_unref),
          request_cancel_(g_cancellable_new(), g_object_unref) {
    }

    /**
     * @brief Stops native dispatch and removes the item before releasing the worker.
     */
    ~LinuxTrayRegistration() {
        if (thread_.joinable()) {
            g_main_context_invoke(context_.get(), Stop, this);
            thread_.join();
        }
    }

private:

    /**
     * @brief Stops the item permanently on the native loop.
     * @param data Registration kept alive by the caller until its thread joins.
     * @return Removes this dispatch source after shutdown is requested.
     */
    static gboolean Stop(gpointer data) {
        auto& self     = *static_cast<LinuxTrayRegistration*>(data);
        self.stopping_ = true;
        self.EndSession();
        return G_SOURCE_REMOVE;
    }

    /**
     * @brief Cancels native work and drains any outstanding watcher reply before reconnecting.
     */
    void EndSession() {
        session_ending_ = true;
        CancelRetry();
        g_cancellable_cancel(request_cancel_.get());
        if (!request_pending_) {
            g_main_loop_quit(loop_.get());
        }
    }

    /**
     * @brief Fails startup when the session bus or watcher stops responding.
     * @param data Registration whose initial acceptance is still pending.
     * @return Removes the startup deadline after it fires.
     */
    static gboolean StartupExpired(gpointer data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        if (!self.reported_start_) {
            self.ReportStart(Unavailable("The desktop tray registration timed out"));
            Stop(data);
        }
        return G_SOURCE_REMOVE;
    }

    /**
     * @brief Registers with a newly observed watcher or queues a replacement for a stale request.
     * @param owner Unique bus name of the watcher.
     * @param data Registration on the same thread-default context.
     */
    static void WatcherAppeared(GDBusConnection*, const gchar*, const gchar* owner, gpointer data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        if (self.session_ending_) {
            return;
        }
        self.owner_ = owner;
        self.CancelRetry();
        self.retry_delay_ = kFirstRetryDelay;
        self.Register();
    }

    /**
     * @brief Clears the retired watcher and fails a fresh request if no watcher was available.
     * @param data Registration on the same thread-default context.
     */
    static void WatcherVanished(GDBusConnection*, const gchar*, gpointer data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        if (self.session_ending_) {
            return;
        }
        self.owner_.clear();
        self.CancelRetry();
        if (!self.reported_start_ && !self.request_pending_) {
            self.ReportStart(Unavailable("The desktop session has no StatusNotifierWatcher"));
            Stop(data);
        }
    }

    /**
     * @brief Marks the retired watcher after GIO has drained its name-watch callbacks.
     * @param data Registration on the same thread-default context.
     */
    static void WatcherReleased(gpointer data) {
        static_cast<LinuxTrayRegistration*>(data)->watcher_released_ = true;
    }

    /**
     * @brief Completes the registration and re-registers after desktop watcher replacement.
     * @param source Session bus connection that sent the request.
     * @param result Completed watcher request.
     * @param data Registration kept alive until outstanding callbacks finish.
     */
    static void Registered(GObject* source, GAsyncResult* result, gpointer data) {
        auto&                 self     = *static_cast<LinuxTrayRegistration*>(data);
        GError*               rawError = nullptr;
        const NotifierVariant reply(
            g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &rawError),
            g_variant_unref);
        const std::unique_ptr<GError, decltype(&g_error_free)> error(rawError, g_error_free);
        self.request_pending_ = false;

        if (self.session_ending_) {
            g_main_loop_quit(self.loop_.get());
            return;
        }
        if (self.owner_ != self.request_owner_ && !self.owner_.empty()) {
            self.Register();
            return;
        }
        if (reply && !self.owner_.empty()) {
            self.retry_delay_ = kFirstRetryDelay;
            self.ReportStart(std::monostate{});
        } else if (!self.reported_start_) {
            self.ReportStart(Unavailable(
                error ? error->message : "The desktop watcher did not accept the tray item"));
            Stop(data);
        } else if (!self.owner_.empty()) {
            self.ScheduleRetry();
        }
    }

    /**
     * @brief Cancels an outstanding registration retry on the owning loop.
     */
    void CancelRetry() noexcept {
        if (retry_) {
            g_source_destroy(retry_.get());
            retry_.reset();
        }
    }

    /**
     * @brief Clears the fired timer and tries the current watcher again.
     * @param data Registration retained while its loop is active.
     * @return Removes the one-shot timer after the retry starts.
     */
    static gboolean Retry(gpointer data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        self.retry_.reset();
        self.Register();
        return G_SOURCE_REMOVE;
    }

    /**
     * @brief Schedules one retry with a bounded backoff on the private desktop context.
     */
    void ScheduleRetry() {
        retry_.reset(g_timeout_source_new(retry_delay_));
        g_source_set_callback(retry_.get(), Retry, this, nullptr);
        g_source_attach(retry_.get(), context_.get());
        retry_delay_ = std::min(retry_delay_ * 2, kMaxRetryDelay);
    }

    /**
     * @brief Sends one asynchronous registration to the current watcher.
     */
    void Register() {
        if (session_ending_ || request_pending_ || owner_.empty()) {
            return;
        }
        request_pending_ = true;
        request_owner_   = owner_;
        // The watcher can inspect exported properties before replying. Keep pumping our context.
        g_dbus_connection_call(
            connection_.get(),
            request_owner_.c_str(),
            kStatusNotifierWatcherPath,
            kStatusNotifierWatcher,
            "RegisterStatusNotifierItem",
            g_variant_new("(s)", g_dbus_connection_get_unique_name(connection_.get())),
            G_VARIANT_TYPE("()"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START,
            kTrayRequestTimeout,
            request_cancel_.get(),
            Registered,
            this);
    }

    /**
     * @brief Retires the current connection when the local message bus closes.
     * @param data Registration on the bus's thread-default context.
     */
    static void BusClosed(GDBusConnection*, gboolean, GError*, gpointer data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        self.ReportStart(Unavailable("The local tray session bus closed"));
        self.EndSession();
    }

    /**
     * @brief Invokes a native tray action or dispatches a D-Bus menu method.
     * @param connection Bus connection that received the method call.
     * @param interfaceName Interface owning the method.
     * @param method Method name supplied by the desktop.
     * @param parameters Borrowed method argument tuple.
     * @param invocation Current method call receiving a result.
     * @param data Registration owning the item and menu.
     */
    static void Call(
        GDBusConnection* connection,
        const gchar*,
        const gchar*,
        const gchar*           interfaceName,
        const gchar*           method,
        GVariant*              parameters,
        GDBusMethodInvocation* invocation,
        gpointer               data) {
        auto& self = *static_cast<LinuxTrayRegistration*>(data);
        if (self.session_ending_ || connection != self.connection_.get()) {
            g_dbus_method_invocation_return_error(
                invocation, G_DBUS_ERROR, G_DBUS_ERROR_DISCONNECTED, "The tray connection closed");
            return;
        }
        try {
            if (std::string_view(interfaceName) == "com.canonical.dbusmenu") {
                HandleStatusNotifierMenuMethod(
                    method, parameters, invocation, self.options_.menu_, self.signal_);
                return;
            }
            const std::string_view action(method);
            if (action == "Activate" || action == "SecondaryActivate") {
                self.signal_({TrayEventKind::ACTIVATED, std::nullopt});
            }
            g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
        } catch (...) {
            // Never unwind through the GDBus C callback trampoline.
            g_dbus_method_invocation_return_error(
                invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "Unable to deliver the tray action");
        }
    }

    /**
     * @brief Reads one immutable tray item or menu property requested by the desktop.
     * @param connection Bus connection that received the property request.
     * @param interfaceName Interface owning the property.
     * @param property Property name supplied by the desktop.
     * @param data Registration owning the item.
     * @return A floating property variant or null for an unknown property.
     */
    static GVariant* Property(
        GDBusConnection* connection,
        const gchar*,
        const gchar*,
        const gchar* interfaceName,
        const gchar* property,
        GError**,
        gpointer data) {
        const auto& self = *static_cast<const LinuxTrayRegistration*>(data);
        if (self.session_ending_ || connection != self.connection_.get()) {
            return nullptr;
        }
        if (std::string_view(interfaceName) == "com.canonical.dbusmenu") {
            return ReadStatusNotifierMenuProperty(property);
        }
        return self.ItemProperty(property);
    }

    /**
     * @brief Builds a D-Bus variant for a status notifier property.
     * @param property Name of the property to read.
     * @return A floating property variant or null when the name is unknown.
     */
    GVariant* ItemProperty(std::string_view property) const {
        const auto* name =
            options_.icon_.empty() && !options_.animation_ ? "application-x-executable" : "";
        if (property == "IconName") {
            return g_variant_new_string(name);
        }
        if (property == "IconPixmap") {
            return g_variant_ref(frames_[frame_].get());
        }
        if (property == "OverlayIconPixmap" || property == "AttentionIconPixmap") {
            return g_variant_new_array(G_VARIANT_TYPE("(iiay)"), nullptr, 0);
        }
        if (property == "Title") {
            return g_variant_new_string(options_.tooltip_.c_str());
        }
        if (property == "ToolTip") {
            return g_variant_new(
                "(s@a(iiay)ss)",
                name,
                g_variant_ref(frames_[frame_].get()),
                options_.tooltip_.c_str(),
                "");
        }
        if (property == "Category") {
            return g_variant_new_string("ApplicationStatus");
        }
        if (property == "Id") {
            return g_variant_new_string(g_dbus_connection_get_unique_name(connection_.get()));
        }
        if (property == "Status") {
            return g_variant_new_string("Active");
        }
        if (property == "Menu") {
            return g_variant_new_object_path(
                options_.menu_.empty() ? "/NO_DBUSMENU" : kStatusNotifierMenuPath);
        }
        if (property == "ItemIsMenu") {
            return g_variant_new_boolean(false);
        }
        if (property == "WindowId") {
            return g_variant_new_uint32(0);
        }
        if (property == "OverlayIconName" || property == "AttentionIconName" ||
            property == "AttentionMovieName" || property == "IconThemePath") {
            return g_variant_new_string("");
        }
        return nullptr;
    }

    /**
     * @brief Exports one interface on the private bus connection.
     * @param path Object path to publish.
     * @param xml Introspection definition owning the interface description.
     * @return Object registration number, or zero on failure.
     */
    guint Export(const char* path, const char* xml) {
        const std::unique_ptr<GDBusNodeInfo, decltype(&g_dbus_node_info_unref)> info(
            g_dbus_node_info_new_for_xml(xml, nullptr), g_dbus_node_info_unref);
        if (!info) {
            return 0;
        }
        static const GDBusInterfaceVTable kInterface{Call, Property, nullptr, {}};
        return g_dbus_connection_register_object(
            connection_.get(), path, info->interfaces[0], &kInterface, this, nullptr, nullptr);
    }

    /**
     * @brief Reports startup once, allowing later host changes to republish independently.
     * @param result Initial publication outcome.
     */
    void ReportStart(ActionResult result) {
        if (!reported_start_) {
            reported_start_ = true;
            published_      = std::holds_alternative<std::monostate>(result);
            started_.set_value(std::move(result));
        }
    }

    /**
     * @brief Waits on the private context so removal can interrupt reconnect backoff.
     * @param delay Milliseconds before the next connection attempt.
     */
    void WaitToReconnect(guint delay) {
        const std::unique_ptr<GSource, decltype(&g_source_unref)> timer(
            g_timeout_source_new(delay), g_source_unref);
        g_source_set_callback(
            timer.get(),
            [](gpointer data) -> gboolean {
                g_main_loop_quit(static_cast<GMainLoop*>(data));
                return G_SOURCE_REMOVE;
            },
            loop_.get(),
            nullptr);
        g_source_attach(timer.get(), context_.get());
        g_main_loop_run(loop_.get());
        g_source_destroy(timer.get());
    }

    /**
     * @brief Update the native pixmap without re-registering the item or its menu.
     * @param data Live registration on its private loop.
     * @return Continue until the registration is removed.
     */
    static gboolean Advance(gpointer data) {
        auto&       self  = *static_cast<LinuxTrayRegistration*>(data);
        const auto& art   = *self.options_.animation_;
        const auto  index = art.current_.load(std::memory_order_relaxed) % self.frames_.size();
        if (index != self.frame_) {
            self.frame_ = index;
            if (self.connection_ && self.published_ && !self.session_ending_) {
                g_dbus_connection_emit_signal(
                    self.connection_.get(),
                    nullptr,
                    kStatusNotifierPath,
                    "org.kde.StatusNotifierItem",
                    "NewIcon",
                    nullptr,
                    nullptr);
            }
        }
        return G_SOURCE_CONTINUE;
    }

    /**
     * @brief Maintains the dedicated session connection while the item remains owned.
     */
    void Run() {
        g_main_context_push_thread_default(context_.get());
        std::unique_ptr<GSource, decltype(&g_source_unref)> animation(nullptr, g_source_unref);
        if (options_.animation_) {
            Advance(this);
            animation.reset(g_timeout_source_new(100));
            g_source_set_callback(animation.get(), Advance, this, nullptr);
            g_source_attach(animation.get(), context_.get());
        }
        auto delay = kFirstRetryDelay;
        while (!stopping_) {
            const bool connected = RunConnected();
            if (!published_ || stopping_) {
                break;
            }
            if (connected) {
                delay = kFirstRetryDelay;
            }
            WaitToReconnect(delay);
            delay = std::min(delay * 2, kMaxRetryDelay);
        }
        if (animation) {
            g_source_destroy(animation.get());
        }
        g_main_context_pop_thread_default(context_.get());
    }

    /**
     * @brief Publishes the item on one connection and drains callbacks before releasing it.
     * @return True when this attempt opened an authenticated connection.
     */
    bool RunConnected() {
        session_ending_ = false;
        owner_.clear();
        request_owner_.clear();
        // The previous session has already delivered the cancellation result for its last call.
        g_cancellable_reset(request_cancel_.get());
        auto bus = OpenLocalSessionBus(context_.get(), request_cancel_.get());
        if (auto* error = std::get_if<Error>(&bus)) {
            ReportStart(std::move(*error));
            return false;
        }
        connection_ = std::get<SessionBus>(std::move(bus));
        if (stopping_ || g_dbus_connection_is_closed(connection_.get())) {
            ReportStart(Unavailable("The local tray session bus closed"));
            g_dbus_connection_close_sync(connection_.get(), nullptr, nullptr);
            connection_.reset();
            return false;
        }

        const auto closed =
            g_signal_connect(connection_.get(), "closed", G_CALLBACK(BusClosed), this);
        const auto item = Export(kStatusNotifierPath, kStatusNotifierXml);
        const auto menu =
            options_.menu_.empty() ? 0 : Export(kStatusNotifierMenuPath, kStatusNotifierMenuXml);
        guint watcher = 0;
        if (item && (menu || options_.menu_.empty())) {
            const std::unique_ptr<GSource, decltype(&g_source_unref)> deadline(
                g_timeout_source_new(kTrayRequestTimeout), g_source_unref);
            g_source_set_callback(deadline.get(), StartupExpired, this, nullptr);
            g_source_attach(deadline.get(), context_.get());
            watcher_released_ = false;
            watcher           = g_bus_watch_name_on_connection(
                connection_.get(),
                kStatusNotifierWatcher,
                G_BUS_NAME_WATCHER_FLAGS_NONE,
                WatcherAppeared,
                WatcherVanished,
                this,
                WatcherReleased);
            if (g_dbus_connection_is_closed(connection_.get())) {
                BusClosed(connection_.get(), false, nullptr, this);
            } else {
                g_main_loop_run(loop_.get());
            }
            g_source_destroy(deadline.get());
            g_bus_unwatch_name(watcher);
        } else {
            ReportStart(Unavailable("The desktop tray object or its menu could not be exported"));
        }
        session_ending_ = true;
        if (menu) {
            g_dbus_connection_unregister_object(connection_.get(), menu);
        }
        if (item) {
            g_dbus_connection_unregister_object(connection_.get(), item);
        }
        g_signal_handler_disconnect(connection_.get(), closed);
        g_dbus_connection_close_sync(connection_.get(), nullptr, nullptr);
        while (watcher && !watcher_released_) {
            // Unwatching can leave GIO work queued on this context until its destroy notifier.
            g_main_context_iteration(context_.get(), true);
        }
        connection_.reset();
        return true;
    }

    // The desktop can read these immutable values until the interface is removed.
    const TrayItemOptions              options_;
    const TrayCallback                 signal_;
    const std::vector<NotifierVariant> frames_;

    /**
     * @brief Last image announced on this registration's private GLib loop.
     */
    std::size_t frame_ = 0;
    // The item owns a private loop, connection and cancellation token for asynchronous
    // registration.
    std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context_;
    std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)>       loop_;
    std::unique_ptr<GCancellable, decltype(&g_object_unref)>       request_cancel_;
    SessionBus                 connection_{nullptr, g_object_unref};
    std::promise<ActionResult> started_;
    std::thread                thread_;
    // Only the loop thread updates watcher identity and pending registration state.
    std::string                                         owner_;
    std::string                                         request_owner_;
    std::unique_ptr<GSource, decltype(&g_source_unref)> retry_{nullptr, g_source_unref};
    guint                                               retry_delay_      = kFirstRetryDelay;
    bool                                                request_pending_  = false;
    bool                                                reported_start_   = false;
    bool                                                published_        = false;
    bool                                                session_ending_   = false;
    bool                                                watcher_released_ = false;
    bool                                                stopping_         = false;
};

}  // namespace

/**
 * @brief Checks for a watcher on the local session bus without starting a desktop service.
 * @return Available when a watcher is present and does not report a missing host.
 */
Availability QueryNativeTray() {
    auto        bus        = OpenLocalSessionBus();
    const auto* connection = std::get_if<SessionBus>(&bus);
    if (!connection) {
        return Availability::UNAVAILABLE;
    }
    const NotifierVariant reply(
        g_dbus_connection_call_sync(
            connection->get(),
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "NameHasOwner",
            g_variant_new("(s)", kStatusNotifierWatcher),
            G_VARIANT_TYPE("(b)"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START,
            kTrayProbeTimeout,
            nullptr,
            nullptr),
        g_variant_unref);
    gboolean present = false;
    if (reply) {
        g_variant_get(reply.get(), "(b)", &present);
    }
    if (present) {
        GError*               rawError = nullptr;
        const NotifierVariant hostReply(
            g_dbus_connection_call_sync(
                connection->get(),
                kStatusNotifierWatcher,
                kStatusNotifierWatcherPath,
                "org.freedesktop.DBus.Properties",
                "Get",
                g_variant_new("(ss)", kStatusNotifierWatcher, "IsStatusNotifierHostRegistered"),
                G_VARIANT_TYPE("(v)"),
                G_DBUS_CALL_FLAGS_NO_AUTO_START,
                kTrayProbeTimeout,
                nullptr,
                &rawError),
            g_variant_unref);
        const std::unique_ptr<GError, decltype(&g_error_free)> error(rawError, g_error_free);
        if (hostReply) {
            const NotifierVariant boxed(
                g_variant_get_child_value(hostReply.get(), 0), g_variant_unref);
            const NotifierVariant host(g_variant_get_variant(boxed.get()), g_variant_unref);
            present = g_variant_is_of_type(host.get(), G_VARIANT_TYPE_BOOLEAN) &&
                      g_variant_get_boolean(host.get());
        } else {
            // Permit older watchers that explicitly report this property as unknown.
            present = g_error_matches(error.get(), G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY);
        }
    }
    g_dbus_connection_close_sync(connection->get(), nullptr, nullptr);
    return present ? Availability::AVAILABLE : Availability::UNAVAILABLE;
}

/**
 * @brief Creates an item that follows the desktop watcher across restarts.
 * @param options Icon, tooltip and menu copied by the native registration.
 * @param signal Worker callback for the item's actions.
 * @return Owning registration or an error from the local desktop.
 */
Result<std::shared_ptr<void>> AddNativeTrayItem(
    const TrayItemOptions& options,
    TrayCallback           signal) {
    return LinuxTrayRegistration::Start(options, std::move(signal));
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
