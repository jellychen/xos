/**
 * @file session-bus.cc
 * @brief Limits Linux desktop integration to local Unix session-bus addresses.
 */

#include "session-bus.h"

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../backend-internal.h"

#include <cstdlib>
#include <memory>
#include <string_view>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Deadline for creating and authenticating a local D-Bus connection, in milliseconds.
 */
constexpr guint kConnectTimeout = 1500;

/**
 * @brief Holds the result while a private main context completes the GIO connection.
 */
struct SessionConnection {
    /**
     * @brief Loop run by the caller until GIO delivers the connection result.
     */
    GMainLoop* loop_;
    /**
     * @brief Connection reference transferred to the caller after authentication.
     */
    GDBusConnection* bus_ = nullptr;
    /**
     * @brief Owned GIO error from a failed or cancelled connection.
     */
    GError* error_ = nullptr;
};

/**
 * @brief Stores the connection outcome and unblocks the caller.
 * @param result Completed asynchronous connection operation.
 * @param data Result storage valid while the caller pumps its private context.
 */
void Connected(GObject*, GAsyncResult* result, gpointer data) {
    auto& connection = *static_cast<SessionConnection*>(data);
    connection.bus_  = g_dbus_connection_new_for_address_finish(result, &connection.error_);
    g_main_loop_quit(connection.loop_);
}

/**
 * @brief Cancels a stalled D-Bus handshake.
 * @param data Cancellable owned by the waiting caller.
 * @return Removes the timeout source.
 */
gboolean CancelConnection(gpointer data) {
    g_cancellable_cancel(G_CANCELLABLE(data));
    return G_SOURCE_REMOVE;
}

/**
 * @brief Checks all alternative transports before handing the address to GIO.
 * @param address D-Bus address from the current session.
 * @return True when each address names a local Unix transport.
 */
bool IsLocalAddress(std::string_view address) {
    while (address.starts_with("unix:") && address.size() > 5) {
        const auto separator = address.find(';');
        if (separator == std::string_view::npos) {
            return true;
        }
        address.remove_prefix(separator + 1);
    }
    return false;
}

/**
 * @brief Resolves the advertised bus address or the current user's standard runtime socket.
 * @return Address to open, or an empty string when no local bus can be selected.
 */
std::string LocalAddress() {
    if (const auto* configured = std::getenv("DBUS_SESSION_BUS_ADDRESS");
        configured && *configured) {
        return IsLocalAddress(configured) ? configured : std::string{};
    }
    const auto* directory = std::getenv("XDG_RUNTIME_DIR");
    if (!directory || directory[0] != '/') {
        return {};
    }
    const auto      socket = std::string(directory) + "/bus";
    std::error_code error;
    if (!std::filesystem::is_socket(socket, error)) {
        return {};
    }
    const std::unique_ptr<char, decltype(&g_free)> escaped(
        g_dbus_address_escape_value(socket.c_str()), g_free);
    return std::string("unix:path=") + escaped.get();
}

}  // namespace

/**
 * @brief Opens an independent local connection without sharing application D-Bus state.
 * @param dispatchContext Context that receives connection notices, or null for a private probe.
 * @param cancellable Optional token shared with the caller and the connection deadline.
 * @return An owning connection or the session-bus failure.
 */
Result<SessionBus> OpenLocalSessionBus(GMainContext* dispatchContext, GCancellable* cancellable) {
    const auto address = LocalAddress();
    if (address.empty()) {
        return Unavailable("A local desktop session bus is required");
    }
    // Connections keep the construction context for close notifications. An owning desktop
    // worker supplies its running context, while a synchronous probe uses an isolated one.
    const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context(
        dispatchContext ? g_main_context_ref(dispatchContext) : g_main_context_new(),
        g_main_context_unref);
    const std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)> loop(
        g_main_loop_new(context.get(), false), g_main_loop_unref);
    const std::unique_ptr<GCancellable, decltype(&g_object_unref)> cancel(
        cancellable ? g_object_ref(cancellable) : g_cancellable_new(), g_object_unref);
    const std::unique_ptr<GSource, decltype(&g_source_unref)> timeout(
        g_timeout_source_new(kConnectTimeout), g_source_unref);
    SessionConnection connection{loop.get()};
    g_source_set_callback(timeout.get(), CancelConnection, cancel.get(), nullptr);
    g_source_attach(timeout.get(), context.get());

    g_main_context_push_thread_default(context.get());
    g_dbus_connection_new_for_address(
        address.c_str(),
        static_cast<GDBusConnectionFlags>(
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
        nullptr,
        cancel.get(),
        Connected,
        &connection);
    g_main_loop_run(loop.get());
    g_source_destroy(timeout.get());
    g_main_context_pop_thread_default(context.get());

    SessionBus                                             bus(connection.bus_, g_object_unref);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(connection.error_, g_error_free);
    if (!bus) {
        return Unavailable(error ? error->message : "Unable to open the local desktop session bus");
    }

    // The session bus can restart without terminating the host application.
    g_dbus_connection_set_exit_on_close(bus.get(), false);
    return bus;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
