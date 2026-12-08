/**
 * @file desktop-portal.cc
 * @brief Reads desktop appearance over a private, deadline-bounded session bus connection.
 */

#include "system-preferences.h"

#ifdef NXR_OS_HAS_DESKTOP_PORTAL

#include "../environment.h"
#include "detail/result.h"

#include "common/functional/scope-exit.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include <gio/gio.h>

namespace XOS::OS::Detail {
namespace {

using Clock      = std::chrono::steady_clock;
using Connection = std::unique_ptr<GDBusConnection, decltype(&g_object_unref)>;
using Variant    = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

// Limit the whole read and pace connection attempts against an unavailable session bus.
constexpr auto kPortalTimeout  = std::chrono::milliseconds(350);
constexpr auto kReconnectDelay = std::chrono::seconds(1);

/**
 * @brief Return the milliseconds left in a short portal operation.
 * @param deadline Shared deadline for connection and request.
 * @return Zero after expiry, or a positive rounded-up timeout.
 */
int RemainingMilliseconds(Clock::time_point deadline) {
    const auto remaining = deadline - Clock::now();
    return remaining > Clock::duration::zero()
               ? static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(remaining).count())
               : 0;
}

/**
 * @brief Resolve the configured session address without launching a bus process.
 * @return A D-Bus address, or an empty string outside a configured session.
 */
std::string SessionAddress() {
    auto address = GetEnv("DBUS_SESSION_BUS_ADDRESS");
    if (address && address.GetValue() && !address.GetValue()->empty()) {
        return std::move(*address.GetValue());
    }
#if GLIB_CHECK_VERSION(2, 36, 0)
    const auto directory = GetEnv("XDG_RUNTIME_DIR");
    if (!directory || !directory.GetValue() || !directory.GetValue()->starts_with('/')) {
        return {};
    }
    auto socket = *directory.GetValue();
    socket.append(socket.ends_with('/') ? "bus" : "/bus");
    const std::unique_ptr<char, decltype(&g_free)> escaped(
        g_dbus_address_escape_value(socket.c_str()), &g_free);
    return std::string("unix:path=") + escaped.get();
#else
    // Older GIO builds can still use an explicitly configured address.
    return {};
#endif
}

/**
 * @brief Holds the connection result until the asynchronous handshake completes.
 */
struct Handshake {
    /**
     * @brief Owned connection on success and completion state of the local callback.
     */
    GDBusConnection* connection_ = nullptr;
    bool             finished_   = false;
};

/**
 * @brief Connect a private bus client and cancel transport I/O at the deadline.
 * @param address Null-terminated address of the configured user session.
 * @param deadline Operation deadline shared with the eventual request.
 * @return Owned connection, or null on timeout or failure.
 */
Connection Connect(const std::string& address, Clock::time_point deadline) {
    const auto remaining = RemainingMilliseconds(deadline);
    if (!remaining) {
        return Connection(nullptr, &g_object_unref);
    }
    const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context(
        g_main_context_new(), &g_main_context_unref);
    const std::unique_ptr<GCancellable, decltype(&g_object_unref)> cancellable(
        g_cancellable_new(), &g_object_unref);
    const std::unique_ptr<GSource, decltype(&g_source_unref)> timeout(
        g_timeout_source_new(static_cast<guint>(remaining)), &g_source_unref);
    g_source_set_callback(
        timeout.get(),
        [](gpointer data) -> gboolean {
            g_cancellable_cancel(static_cast<GCancellable*>(data));
            return G_SOURCE_REMOVE;
        },
        cancellable.get(),
        nullptr);
    g_source_attach(timeout.get(), context.get());
    const auto destroy =
        XOS::Common::ScopeExit([&]() noexcept { g_source_destroy(timeout.get()); });

    // Use a private context so a getter never dispatches the caller's UI callbacks.
    g_main_context_push_thread_default(context.get());
    const auto pop = XOS::Common::ScopeExit(
        [&]() noexcept { g_main_context_pop_thread_default(context.get()); });
    Handshake      handshake;
    constexpr auto flags = static_cast<GDBusConnectionFlags>(
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
        G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION);
    g_dbus_connection_new_for_address(
        address.c_str(),
        flags,
        nullptr,
        cancellable.get(),
        [](GObject*, GAsyncResult* result, gpointer data) {
            auto& state       = *static_cast<Handshake*>(data);
            state.connection_ = g_dbus_connection_new_for_address_finish(result, nullptr);
            state.finished_   = true;
        },
        &handshake);
    while (!handshake.finished_) {
        g_main_context_iteration(context.get(), TRUE);
    }
    return Connection(handshake.connection_, &g_object_unref);
}

/**
 * @brief Reuses the current session connection and rate-limits failed reconnects.
 */
class PortalConnections {
public:

    /**
     * @brief Obtain a reference to the current private bus connection.
     * @param address Address derived from the current host session.
     * @param deadline Deadline including time spent waiting for a concurrent handshake.
     * @return Shared connection or an empty pointer.
     */
    std::shared_ptr<GDBusConnection> Get(std::string_view address, Clock::time_point deadline) {
        std::unique_lock lock(mutex_, std::defer_lock);
        if (!lock.try_lock_until(deadline)) {
            return {};
        }
        if (address != address_) {
            address_.assign(address);
            connection_.reset();
            retry_after_ = {};
        }
        if (connection_ && !g_dbus_connection_is_closed(connection_.get())) {
            return connection_;
        }
        if (Clock::now() < retry_after_) {
            return {};
        }

        auto connected = Connect(address_, deadline);
        if (!connected) {
            connection_.reset();
            retry_after_ = Clock::now() + kReconnectDelay;
            return {};
        }

        // This connection is private. The session bus may restart while the process survives.
        g_dbus_connection_set_exit_on_close(connected.get(), FALSE);
        connection_  = std::move(connected);
        retry_after_ = {};
        return connection_;
    }

private:

    /**
     * @brief Serializes reconnects and protects the cached address, connection and retry time.
     */
    std::timed_mutex                 mutex_;
    std::string                      address_;
    std::shared_ptr<GDBusConnection> connection_;
    Clock::time_point                retry_after_{};
};

}  // namespace

/**
 * @brief Read the portal color scheme using one deadline for both transport steps.
 * @return Explicit light or dark appearance, or an unsupported error.
 */
Result<SystemTheme> ReadDesktopPortalTheme() {
    const auto address = SessionAddress();
    if (address.empty()) {
        return Unsupported<SystemTheme>();
    }

    // The cache stays valid if a process exits while a reader is unwinding.
    static auto* const connections = new PortalConnections;
    const auto         deadline    = Clock::now() + kPortalTimeout;
    const auto         bus         = connections->Get(address, deadline);
    const auto         remaining   = RemainingMilliseconds(deadline);
    if (!bus || !remaining) {
        return Unsupported<SystemTheme>();
    }

    Variant response(
        g_dbus_connection_call_sync(
            bus.get(),
            "org.freedesktop.portal.Desktop",
            "/org/freedesktop/portal/desktop",
            "org.freedesktop.portal.Settings",
            "Read",
            g_variant_new("(ss)", "org.freedesktop.appearance", "color-scheme"),
            G_VARIANT_TYPE("(v)"),
            G_DBUS_CALL_FLAGS_NONE,
            remaining,
            nullptr,
            nullptr),
        &g_variant_unref);
    if (!response) {
        return Unsupported<SystemTheme>();
    }

    const Variant wrapped(g_variant_get_child_value(response.get(), 0), &g_variant_unref);
    Variant       value(g_variant_get_variant(wrapped.get()), &g_variant_unref);
    // Older settings implementations return a second variant around the uint32.
    if (g_variant_is_of_type(value.get(), G_VARIANT_TYPE_VARIANT)) {
        value.reset(g_variant_get_variant(value.get()));
    }
    if (!g_variant_is_of_type(value.get(), G_VARIANT_TYPE_UINT32)) {
        return Unsupported<SystemTheme>();
    }
    const auto scheme = g_variant_get_uint32(value.get());
    if (scheme != 1 && scheme != 2) {
        return Unsupported<SystemTheme>();
    }
    return Result<SystemTheme>::Success(scheme == 1 ? SystemTheme::DARK : SystemTheme::LIGHT);
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_HAS_DESKTOP_PORTAL
