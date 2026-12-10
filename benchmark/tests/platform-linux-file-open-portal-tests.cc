/**
 * @file platform-linux-file-open-portal-tests.cc
 * @brief Verifies file chooser requests from a Linux process without a display connection.
 */

#include "../../components/platform/adapter.h"

#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)
#include "../../common/files/temporary-directory.h"
#include "../../common/functional/scope-exit.h"

#include <gio/gio.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <stdexcept>
#include <thread>
#endif

#include <iostream>

#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)
namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;

/**
 * @brief Intraprocess stand-in for the system portal, observing one FD and option set.
 */
struct PortalProbe {
    /**
     * @brief True when the incoming request asks for an unparented chooser on the test document.
     */
    bool received_ = false;
};

/**
 * @brief Fails the test when its private portal or native request violates a contract.
 * @param condition Required result.
 * @param message Diagnostic for the failed condition.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Checks the actual chooser message and replies to the native caller.
 * @param parameters D-Bus method arguments from the backend.
 * @param request Invocation whose message carries the document descriptor.
 * @param probe Borrowed fixture that records the observation.
 */
void ReceiveFile(GVariant* parameters, GDBusMethodInvocation* request, PortalProbe& probe) {
    const gchar* parent = nullptr;
    gint         handle = -1;
    GVariant*    value  = nullptr;
    g_variant_get(parameters, "(&sh@a{sv})", &parent, &handle, &value);
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> options(value, g_variant_unref);
    gboolean                                                    ask = FALSE;
    g_variant_lookup(options.get(), "ask", "b", &ask);
    auto* descriptors =
        g_dbus_message_get_unix_fd_list(g_dbus_method_invocation_get_message(request));
    if (descriptors) {
        const int fd = g_unix_fd_list_get(descriptors, handle, nullptr);
        if (fd >= 0) {
            constexpr std::string_view kPayload = "File chooser fixture";
            std::array<char, 64>       bytes{};
            const auto                 count = read(fd, bytes.data(), bytes.size());
            close(fd);
            probe.received_ = ask && !*parent && count == static_cast<ssize_t>(kPayload.size()) &&
                              std::string_view(bytes.data(), kPayload.size()) == kPayload;
        }
    }
    g_dbus_method_invocation_return_value(request, g_variant_new("(o)", "/test/open_file"));
}

/**
 * @brief Runs a portal over a private session bus and submits the request from another thread.
 */
void CheckPortal() {
    unsetenv("DISPLAY");
    unsetenv("WAYLAND_DISPLAY");
    const std::unique_ptr<GTestDBus, decltype(&g_object_unref)> bus(
        g_test_dbus_new(G_TEST_DBUS_NONE), g_object_unref);
    g_test_dbus_up(bus.get());
    const std::unique_ptr<GDBusConnection, decltype(&g_object_unref)> connection(
        g_dbus_connection_new_for_address_sync(
            g_test_dbus_get_bus_address(bus.get()),
            static_cast<GDBusConnectionFlags>(
                G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr,
            nullptr,
            nullptr),
        g_object_unref);
    Require(connection != nullptr, "Could not start the private Portal bus");

    // Match OpenURI v3's metadata and its OpenFile method, including the Unix FD handle.
    constexpr char kIntrospection[] =
        "<node><interface name='org.freedesktop.portal.OpenURI'>"
        "<property name='version' type='u' access='read'/>"
        "<method name='OpenFile'><arg type='s' direction='in'/><arg type='h' direction='in'/>"
        "<arg type='a{sv}' direction='in'/><arg type='o' direction='out'/></method>"
        "</interface></node>";
    const std::unique_ptr<GDBusNodeInfo, decltype(&g_dbus_node_info_unref)> metadata(
        g_dbus_node_info_new_for_xml(kIntrospection, nullptr), g_dbus_node_info_unref);
    Require(metadata != nullptr, "Could not parse the fixture portal interface");
    static const GDBusInterfaceVTable kHandlers{
        [](GDBusConnection*,
           const gchar*,
           const gchar*,
           const gchar*,
           const gchar*,
           GVariant*              parameters,
           GDBusMethodInvocation* request,
           gpointer               userData) {
            ReceiveFile(parameters, request, *static_cast<PortalProbe*>(userData));
        },
        [](GDBusConnection*,
           const gchar*,
           const gchar*,
           const gchar*,
           const gchar*,
           GError**,
           gpointer) { return g_variant_new_uint32(3); },
        nullptr,
        {}};
    PortalProbe probe;
    const auto  object = g_dbus_connection_register_object(
        connection.get(),
        "/org/freedesktop/portal/desktop",
        metadata->interfaces[0],
        &kHandlers,
        &probe,
        nullptr,
        nullptr);
    Require(object != 0, "Could not export the private Portal object");
    const XOS::Common::ScopeExit unexport(
        [&]() noexcept { g_dbus_connection_unregister_object(connection.get(), object); });
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> owner(
        g_dbus_connection_call_sync(
            connection.get(),
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "RequestName",
            g_variant_new("(su)", "org.freedesktop.portal.Desktop", 0U),
            G_VARIANT_TYPE("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            3000,
            nullptr,
            nullptr),
        g_variant_unref);
    Require(owner != nullptr, "Could not publish the private Portal name");

    auto fixture = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(fixture), "Could not create the portal file fixture directory");
    const auto path = fixture.GetValue().Path() / "portal file.txt";
    std::ofstream(path) << "File chooser fixture";
    auto result = std::async(std::launch::async, [&]() -> bool {
        const auto backend = CreateBackend();
        return backend->Query(Capability::CHOOSE_FILE_APPLICATION) == Availability::AVAILABLE &&
               std::holds_alternative<std::monostate>(
                   backend->OpenFile(path, {FileOpenMode::CHOOSE_APPLICATION, {}}));
    });
    // GIO delivers the private portal's callbacks on the thread that registered the object.
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    while (result.wait_for(0s) != std::future_status::ready) {
        Require(std::chrono::steady_clock::now() < deadline, "The native portal request timed out");
        g_main_context_iteration(nullptr, FALSE);
        std::this_thread::sleep_for(1ms);
    }
    Require(
        result.get() && probe.received_, "The portal did not receive the expected chooser request");
}

}  // namespace
#endif

/**
 * @brief Runs the private session-bus integration test when GIO was linked.
 * @return Zero on success, or nonzero when the chooser contract failed.
 */
int main() {
#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)
    const std::unique_ptr<gchar, decltype(&g_free)> daemon(
        g_find_program_in_path("dbus-daemon"), g_free);
    if (!daemon) {
        std::cout << "Private portal integration requires dbus-daemon\n";
        return 0;
    }
    try {
        CheckPortal();
        std::cout << "Linux portal accepted the file chooser request without display variables\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
#else
    std::cout << "Private portal integration requires GIO\n";
#endif
    return 0;
}
