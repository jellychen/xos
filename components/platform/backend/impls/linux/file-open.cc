/**
 * @file file-open.cc
 * @brief Opens Linux documents through registered GIO handlers or the desktop portal.
 */

#include "../../file-open-native.h"

#if defined(NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS)

#include "../../backend-internal.h"
#include "common/functional/scope-exit.h"

#include <fcntl.h>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <memory>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Service name, object path and interface of the desktop OpenURI portal.
 */
constexpr auto kPortalService = "org.freedesktop.portal.Desktop";
constexpr auto kPortalPath    = "/org/freedesktop/portal/desktop";
constexpr auto kOpenInterface = "org.freedesktop.portal.OpenURI";
/**
 * @brief Time budget in milliseconds for each D-Bus method submission.
 */
constexpr int kPortalTimeout = 3000;

/**
 * @brief Checks whether the process has a display address available for application launch.
 * @return True for a configured X11 or Wayland desktop.
 */
bool HasDisplay() {
    const auto* x11     = std::getenv("DISPLAY");
    const auto* wayland = std::getenv("WAYLAND_DISPLAY");
    return (x11 && *x11) || (wayland && *wayland);
}

/**
 * @brief Categorizes a GIO failure without exposing desktop environment details.
 * @param error Borrowed GIO error, or null when the provider returned no diagnostic.
 * @return A portable failure specific to the launch operation.
 */
Error LaunchFailure(const GError* error) {
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED) ||
        g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_ACCES)) {
        return {ErrorCode::PERMISSION_DENIED, "The desktop denied the file open request"};
    }
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_NO_SPACE) ||
        g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TOO_MANY_OPEN_FILES) ||
        g_error_matches(error, G_SPAWN_ERROR, G_SPAWN_ERROR_NOMEM)) {
        return {ErrorCode::RESOURCE_EXHAUSTED, "The desktop could not allocate launch resources"};
    }
    return Unavailable("The desktop could not open the file with the requested application");
}

/**
 * @brief Obtains a private session connection whose sender survives the chooser request.
 * @param error Receives a GIO connection failure, if any.
 * @return A retained connection, replaced when the session bus is restarted.
 */
std::shared_ptr<GDBusConnection> PortalConnection(GError** error) {
    static std::mutex                       mutex;
    static std::shared_ptr<GDBusConnection> connection;
    const std::lock_guard                   lock(mutex);
    if (connection && !g_dbus_connection_is_closed(connection.get())) {
        return connection;
    }
    const std::unique_ptr<gchar, decltype(&g_free)> address(
        g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SESSION, nullptr, error), g_free);
    if (!address) {
        return {};
    }
    auto* native = g_dbus_connection_new_for_address_sync(
        address.get(),
        static_cast<GDBusConnectionFlags>(
            G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
            G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
        nullptr,
        nullptr,
        error);
    if (!native) {
        return {};
    }
    // The portal cancels pending requests if their sender disconnects before the user acts.
    connection = std::shared_ptr<GDBusConnection>(native, g_object_unref);
    return connection;
}

/**
 * @brief Checks that the portal implements the explicit ask option.
 * @param connection Borrowed session bus connection.
 * @return Available from OpenURI version 3 onwards, or the portal capability error.
 */
ActionResult CheckPortal(GDBusConnection* connection) {
    GError*                                                     failure = nullptr;
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> version(
        g_dbus_connection_call_sync(
            connection,
            kPortalService,
            kPortalPath,
            "org.freedesktop.DBus.Properties",
            "Get",
            g_variant_new("(ss)", kOpenInterface, "version"),
            G_VARIANT_TYPE("(v)"),
            G_DBUS_CALL_FLAGS_NONE,
            kPortalTimeout,
            nullptr,
            &failure),
        g_variant_unref);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(failure, g_error_free);
    if (!version) {
        if (g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
            g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD) ||
            g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_INTERFACE) ||
            g_error_matches(failure, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY)) {
            return Unsupported();
        }
        return LaunchFailure(failure);
    }
    GVariant* value = nullptr;
    g_variant_get(version.get(), "(v)", &value);
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> number(value, g_variant_unref);
    if (!g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32) || g_variant_get_uint32(value) < 3) {
        return Unsupported();
    }
    return std::monostate{};
}

/**
 * @brief Queries or requests an application chooser on the user's session bus.
 * @param path Absolute regular file to send, or null to check the portal only.
 * @return The accepted request or a portable portal or filesystem error.
 */
ActionResult UsePortalChooser(const std::filesystem::path* path) {
    GError*                                                busError = nullptr;
    const auto                                             bus      = PortalConnection(&busError);
    const std::unique_ptr<GError, decltype(&g_error_free)> connectionError(busError, g_error_free);
    if (!bus) {
        return LaunchFailure(busError);
    }
    auto available = CheckPortal(bus.get());
    if (!path || std::holds_alternative<Error>(available)) {
        return available;
    }

    // Retest the opened file so replacing the path with a special file cannot block the request.
    const int fd = open(path->c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return FileError({errno, std::generic_category()});
    }
    const XOS::Common::ScopeExit closeFile([&]() noexcept { close(fd); });
    struct stat                  status{};
    if (fstat(fd, &status) != 0) {
        return FileError({errno, std::generic_category()});
    }
    if (!S_ISREG(status.st_mode)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "The path must identify a regular file"};
    }
    const std::unique_ptr<GUnixFDList, decltype(&g_object_unref)> descriptors(
        g_unix_fd_list_new(), g_object_unref);
    GError*   descriptorError = nullptr;
    const int index           = g_unix_fd_list_append(descriptors.get(), fd, &descriptorError);
    const std::unique_ptr<GError, decltype(&g_error_free)> attachmentError(
        descriptorError, g_error_free);
    if (index < 0) {
        return LaunchFailure(descriptorError);
    }

    // Empty parent identifies a windowless request. The portal owns the subsequent UI.
    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE_VARDICT);
    g_variant_builder_add(&options, "{sv}", "ask", g_variant_new_boolean(TRUE));
    GError*                                                     requestError = nullptr;
    const std::unique_ptr<GVariant, decltype(&g_variant_unref)> request(
        g_dbus_connection_call_with_unix_fd_list_sync(
            bus.get(),
            kPortalService,
            kPortalPath,
            kOpenInterface,
            "OpenFile",
            g_variant_new("(sha{sv})", "", index, &options),
            G_VARIANT_TYPE("(o)"),
            G_DBUS_CALL_FLAGS_NONE,
            kPortalTimeout,
            descriptors.get(),
            nullptr,
            nullptr,
            &requestError),
        g_variant_unref);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(requestError, g_error_free);
    if (!request) {
        return LaunchFailure(requestError);
    }
    return std::monostate{};
}

}  // namespace

/**
 * @brief Checks the Linux display and portal dependencies for the requested mode.
 * @param mode Explicit application or system chooser mode.
 * @return Availability of the selected launch mechanism in this process.
 */
Availability QueryNativeFileOpen(FileOpenMode mode) {
    if (mode == FileOpenMode::CHOOSE_APPLICATION) {
        // The portal owns its window. A background process can use the user's bus directly.
        const auto result = UsePortalChooser(nullptr);
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        return Availability::AVAILABLE;
    }
    return HasDisplay() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
}

/**
 * @brief Opens one regular file via the desktop portal or a registered desktop ID.
 * @param path Validated absolute path to a regular file.
 * @param options Handler selection and desktop ID, when specified.
 * @return Submission success or the portable desktop failure.
 */
ActionResult OpenNativeFile(const std::filesystem::path& path, const FileOpenOptions& options) {
    if (options.mode_ == FileOpenMode::CHOOSE_APPLICATION) {
        return UsePortalChooser(&path);
    }
    if (!HasDisplay()) {
        return Unavailable("No desktop session is available");
    }

    const std::unique_ptr<GDesktopAppInfo, decltype(&g_object_unref)> app(
        g_desktop_app_info_new(options.application_id_.c_str()), g_object_unref);
    if (!app) {
        return Unavailable("The requested Linux desktop application is not installed");
    }
    const std::unique_ptr<GFile, decltype(&g_object_unref)> file(
        g_file_new_for_path(path.c_str()), g_object_unref);
    GList      files{file.get(), nullptr, nullptr};
    GError*    launchError = nullptr;
    const bool launched = g_app_info_launch(G_APP_INFO(app.get()), &files, nullptr, &launchError);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(launchError, g_error_free);
    if (!launched) {
        return LaunchFailure(launchError);
    }
    return std::monostate{};
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_FILE_OPEN_OPTIONS
