/**
 * @file platform-linux-tray-tests.cc
 * @brief Exercises the Linux status notifier protocol and recovery on a private session bus.
 */

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../common/files/temporary-directory.h"
#include "platform/backend/backend.h"
#include "platform/backend/impls/linux/session-bus.h"
#include "platform/backend/impls/linux/status-notifier-icon.h"
#include "platform/backend/impls/linux/status-notifier-menu.h"
#include "platform/backend/impls/linux/status-notifier-protocol.h"

#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <sys/stat.h>
#endif
#include <sys/wait.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <fstream>
#include <future>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {

using namespace XOS::Platform;
using namespace XOS::Platform::Internal;
using namespace std::chrono_literals;

/**
 * @brief Minimal watcher contract exported by the private test bus.
 */
constexpr char kTestWatcherXml[] = R"XML(
<node>
  <interface name="org.kde.StatusNotifierWatcher">
    <property name="IsStatusNotifierHostRegistered" type="b" access="read"/>
    <method name="RegisterStatusNotifierItem">
      <arg type="s" direction="in"/>
    </method>
  </interface>
</node>
)XML";

/**
 * @brief Fails the test with a diagnostic if the required condition is false.
 * @param condition Condition to verify.
 * @param message Diagnostic for a failed assertion.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Extracts a successful system result or raises its diagnostic.
 * @tparam T Expected successful type.
 * @param result Backend result from the test operation.
 * @return The successful value moved to the caller.
 */
template <class T>
T Value(Result<T> result) {
    if (const auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<T>(std::move(result));
}

/**
 * @brief Performs a bounded test call without activating an unrelated service.
 * @param connection Borrowed private test connection.
 * @param name Destination bus name.
 * @param path Destination object path.
 * @param interfaceName Interface defining the method.
 * @param method Requested D-Bus method.
 * @param parameters Method arguments.
 * @param type Expected reply tuple type.
 * @return Owning reply or an empty variant for a failed call.
 */
NotifierVariant Call(
    GDBusConnection*    connection,
    const char*         name,
    const char*         path,
    const char*         interfaceName,
    const char*         method,
    GVariant*           parameters,
    const GVariantType* type) {
    return {
        g_dbus_connection_call_sync(
            connection,
            name,
            path,
            interfaceName,
            method,
            parameters,
            type,
            G_DBUS_CALL_FLAGS_NO_AUTO_START,
            2000,
            nullptr,
            nullptr),
        g_variant_unref};
}

/**
 * @brief Verifies the icon and D-Bus layout without a desktop or bus daemon.
 */
void CheckProtocolValues() {
    TrayAnimation art;
    art.side_ = 1;
    art.frames_ = {{255, 18, 52, 86}, {128, 7, 8, 9}};
    const auto frames = Value(EncodeStatusNotifierFrames(art));
    Require(frames.size() == 2, "Expected two independent icon frames");
    art.frames_[1].clear();
    const auto invalid = EncodeStatusNotifierFrames(art);
    const auto* bad = std::get_if<Error>(&invalid);
    Require(bad && bad->code_ == ErrorCode::INVALID_ARGUMENT, "Truncated ARGB frame accepted");
    const NotifierVariant image(g_variant_get_child_value(frames[1].get(), 0), g_variant_unref);
    gint width = 0, height = 0;
    GVariant* payload = nullptr;
    g_variant_get(image.get(), "(ii@ay)", &width, &height, &payload);
    const NotifierVariant bytes(payload, g_variant_unref);
    gsize count = 0;
    const auto* argb = static_cast<const guint8*>(g_variant_get_fixed_array(payload, &count, 1));
    Require(width == 1 && height == 1 && count == 4 && argb && argb[0] == 128 &&
            argb[1] == 7 && argb[2] == 8 && argb[3] == 9,
            "Cached pixmap must preserve original ARGB bytes");

    const std::vector<TrayMenuItem> items{
        {41, "Open"},
        {87, "Disabled", false}
    };
    const NotifierVariant noFilter(
        g_variant_ref_sink(g_variant_new_strv(nullptr, 0)), g_variant_unref);
    const NotifierVariant reply(
        g_variant_ref_sink(BuildStatusNotifierMenuLayout(items, 0, -1, noFilter.get())),
        g_variant_unref);
    Require(
        g_variant_is_of_type(reply.get(), G_VARIANT_TYPE("(u(ia{sv}av))")),
        "D-Bus menu layout has the wrong signature");
    const NotifierVariant layout(g_variant_get_child_value(reply.get(), 1), g_variant_unref);
    const NotifierVariant children(g_variant_get_child_value(layout.get(), 2), g_variant_unref);
    Require(g_variant_n_children(children.get()) == 2, "D-Bus menu did not include both actions");

    const NotifierVariant child(g_variant_get_child_value(children.get(), 1), g_variant_unref);
    const NotifierVariant details(g_variant_get_variant(child.get()), g_variant_unref);
    const NotifierVariant properties(g_variant_get_child_value(details.get(), 1), g_variant_unref);
    gint32                id      = 0;
    gboolean              enabled = true;
    g_variant_get_child(details.get(), 0, "i", &id);
    Require(
        id == 2 && g_variant_lookup(properties.get(), "enabled", "b", &enabled) && !enabled,
        "D-Bus menu did not preserve the disabled state");
    Require(
        !BuildStatusNotifierMenuLayout(items, 91, -1, noFilter.get()),
        "Unknown D-Bus action IDs must be rejected");

    const auto icon = Value(ReadStatusNotifierIcon({}));
    Require(
        g_variant_is_of_type(icon.get(), G_VARIANT_TYPE("a(iiay)")) &&
            g_variant_n_children(icon.get()) == 0,
        "The default theme icon must use an empty pixmap array");
#if !defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
    const auto  customIcon = ReadStatusNotifierIcon("icon.png");
    const auto* error      = std::get_if<Error>(&customIcon);
    Require(
        error && error->code_ == ErrorCode::UNSUPPORTED,
        "A custom icon must report that the decoder is missing");
#endif
}

#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
/**
 * @brief Writes a valid image at the dimensions used by tray decoder fixtures.
 * @param path Destination in the private test directory.
 * @param width Encoded image width in pixels.
 */
void WriteIcon(const std::filesystem::path& path, int width) {
    const std::unique_ptr<GdkPixbuf, decltype(&g_object_unref)> image(
        gdk_pixbuf_new(GDK_COLORSPACE_RGB, true, 8, width, 1), g_object_unref);
    Require(static_cast<bool>(image), "Could not allocate a test icon");
    gdk_pixbuf_fill(image.get(), 0x112233ff);
    Require(
        gdk_pixbuf_save(image.get(), path.c_str(), "png", nullptr, nullptr),
        "Could not write a test icon");
}

/**
 * @brief Verifies image bounds and ARGB conversion before the tray attempts to register.
 */
void CheckIconLoading() {
    const auto directory = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(directory), "Could not create a tray icon fixture directory");
    const auto path = directory.GetValue().Path() / "icon.png";
    WriteIcon(path, 2);
    const auto pixmaps = Value(ReadStatusNotifierIcon(path));
    Require(g_variant_n_children(pixmaps.get()) == 1, "The icon did not provide one pixmap");
    const NotifierVariant slot(g_variant_get_child_value(pixmaps.get(), 0), g_variant_unref);
    GVariant*             pixels = nullptr;
    gint                  width = 0, height = 0;
    g_variant_get(slot.get(), "(ii@ay)", &width, &height, &pixels);
    const NotifierVariant ownedPixels(pixels, g_variant_unref);
    gsize                 count = 0;
    const auto* data = static_cast<const guint8*>(g_variant_get_fixed_array(pixels, &count, 1));
    Require(
        width == 48 && height == 24 && data && count == 48 * 24 * 4 && data[0] == 0xff &&
            data[1] == 0x11 && data[2] == 0x22 && data[3] == 0x33,
        "The icon must preserve proportions and send pixels in ARGB order");

    const auto requireRejected = [](const std::filesystem::path& invalid) {
        const auto  rejected = ReadStatusNotifierIcon(invalid);
        const auto* error    = std::get_if<Error>(&rejected);
        Require(error && error->code_ == ErrorCode::INVALID_ARGUMENT, "An invalid icon was read");
    };
    WriteIcon(path, 4097);
    requireRejected(path);
    std::filesystem::resize_file(path, 8 * 1024 * 1024 + 1);
    requireRejected(path);
    const auto fifo = directory.GetValue().Path() / "icon.fifo";
    Require(mkfifo(fifo.c_str(), 0600) == 0, "Could not create a non-regular icon fixture");
    requireRejected(fifo);
}
#endif

/**
 * @brief Runs an isolated watcher that inspects each item before accepting registration.
 */
class TestWatcher final {
public:

    /**
     * @brief Starts a replacement desktop watcher on the current private test bus.
     * @param failures Number of initial requests to reject while the desktop initializes.
     */
    explicit TestWatcher(unsigned failures = 0)
        : context_(g_main_context_new(), g_main_context_unref),
          loop_(g_main_loop_new(context_.get(), false), g_main_loop_unref),
          failures_(failures) {
        std::promise<std::string> started;
        auto                      ready = started.get_future();
        thread_ = std::thread([this, started = std::move(started)]() mutable { Run(started); });
        if (const auto error = ready.get(); !error.empty()) {
            thread_.join();
            throw std::runtime_error("The private watcher could not be started: " + error);
        }
    }

    /**
     * @brief Stops the fake host and releases its well-known bus name.
     */
    ~TestWatcher() {
        g_main_context_invoke(context_.get(), Quit, loop_.get());
        thread_.join();
    }

    /**
     * @brief Waits for the tray item to register with this instance of the watcher.
     * @param failure Diagnostic if no registration arrives before the deadline.
     * @return Registered item service name.
     */
    std::string WaitForItem(
        const char* failure = "The item did not register with the private watcher") {
        std::unique_lock lock(mutex_);
        Require(registered_.wait_for(lock, 5s, [&] { return !service_.empty(); }), failure);
        return service_;
    }

    /**
     * @brief Waits until the replacement watcher has received a registration attempt.
     */
    void WaitForAttempt() {
        std::unique_lock lock(mutex_);
        Require(
            registered_.wait_for(lock, 5s, [&] { return attempts_ != 0; }),
            "The replacement watcher did not receive a registration attempt");
    }

    /**
     * @brief Counts attempted registrations received by this instance.
     * @return Number of calls received from the tray item.
     */
    unsigned Attempts() {
        const std::lock_guard lock(mutex_);
        return attempts_;
    }

    /**
     * @brief Returns the fake desktop connection for issuing item and menu calls.
     * @return Borrowed connection valid for the lifetime of the watcher.
     */
    GDBusConnection* Connection() const {
        return connection_.get();
    }

    /**
     * @brief Changes whether the private watcher advertises a tray host.
     * @param available Whether the fake desktop can display items.
     */
    void SetHostAvailable(bool available) {
        host_available_ = available;
    }

    /**
     * @brief Controls whether the probe receives a D-Bus failure from the watcher.
     * @param failed Whether the watcher should reject the property request.
     */
    void SetHostFault(bool failed) {
        host_fault_ = failed;
    }

private:

    /**
     * @brief Answers the status notifier host availability probe.
     * @param property Name of the requested watcher property.
     * @param error Receives the simulated error when the watcher cannot answer.
     * @param data Owning test watcher.
     * @return Floating boolean property or null for an unknown property.
     */
    static GVariant* Property(
        GDBusConnection*,
        const gchar*,
        const gchar*,
        const gchar*,
        const gchar* property,
        GError**     error,
        gpointer     data) {
        const auto& watcher = *static_cast<const TestWatcher*>(data);
        if (watcher.host_fault_.load()) {
            g_set_error_literal(error, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "Test watcher failure");
            return nullptr;
        }
        return std::string_view(property) == "IsStatusNotifierHostRegistered"
                   ? g_variant_new_boolean(watcher.host_available_.load())
                   : nullptr;
    }

    /**
     * @brief Stops the fake watcher's loop.
     * @param data Live main loop owned by this watcher.
     * @return Removes the stop dispatch from the context.
     */
    static gboolean Quit(gpointer data) {
        g_main_loop_quit(static_cast<GMainLoop*>(data));
        return G_SOURCE_REMOVE;
    }

    /**
     * @brief Confirms that the item responds to property reads during registration.
     * @param connection Fake tray host connection.
     * @param parameters Item service name passed to the watcher.
     * @param invocation Registration call awaiting a reply.
     * @param data Owning test watcher.
     */
    static void Register(
        GDBusConnection* connection,
        const gchar*,
        const gchar*,
        const gchar*,
        const gchar*,
        GVariant*              parameters,
        GDBusMethodInvocation* invocation,
        gpointer               data) {
        auto& watcher = *static_cast<TestWatcher*>(data);
        {
            const std::lock_guard lock(watcher.mutex_);
            ++watcher.attempts_;
            watcher.registered_.notify_all();
        }
        if (watcher.failures_ > 0) {
            --watcher.failures_;
            g_dbus_method_invocation_return_error(
                invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "Tray host is still initializing");
            return;
        }
        const gchar* name = nullptr;
        g_variant_get(parameters, "(&s)", &name);
        const auto property = Call(
            connection,
            name,
            kStatusNotifierPath,
            "org.freedesktop.DBus.Properties",
            "Get",
            g_variant_new("(ss)", "org.kde.StatusNotifierItem", "Status"),
            G_VARIANT_TYPE("(v)"));
        if (!property) {
            g_dbus_method_invocation_return_error(
                invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED, "Item does not serve properties");
            return;
        }
        {
            std::lock_guard lock(watcher.mutex_);
            watcher.service_ = name;
            watcher.registered_.notify_all();
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("()"));
    }

    /**
     * @brief Acquires the watcher bus name and serves registration calls until stopped.
     * @param started Promise reporting a diagnostic or an empty string when ready.
     */
    void Run(std::promise<std::string>& started) {
        g_main_context_push_thread_default(context_.get());
        auto bus = OpenLocalSessionBus(context_.get());
        if (auto* connection = std::get_if<SessionBus>(&bus)) {
            connection_      = std::move(*connection);
            const auto claim = Call(
                connection_.get(),
                "org.freedesktop.DBus",
                "/org/freedesktop/DBus",
                "org.freedesktop.DBus",
                "RequestName",
                g_variant_new("(su)", kStatusNotifierWatcher, 4U),
                G_VARIANT_TYPE("(u)"));
            guint32 owner = 0;
            if (claim) {
                g_variant_get(claim.get(), "(u)", &owner);
            }
            const std::unique_ptr<GDBusNodeInfo, decltype(&g_dbus_node_info_unref)> info(
                g_dbus_node_info_new_for_xml(kTestWatcherXml, nullptr), g_dbus_node_info_unref);
            const GDBusInterfaceVTable table{Register, Property, nullptr, {}};
            const auto exported = owner == 1 && info ? g_dbus_connection_register_object(
                                                           connection_.get(),
                                                           kStatusNotifierWatcherPath,
                                                           info->interfaces[0],
                                                           &table,
                                                           this,
                                                           nullptr,
                                                           nullptr)
                                                     : 0;
            started.set_value(exported ? "" : "Could not claim the watcher name or export it");
            if (exported) {
                g_main_loop_run(loop_.get());
                g_dbus_connection_unregister_object(connection_.get(), exported);
            }
            g_dbus_connection_close_sync(connection_.get(), nullptr, nullptr);
        } else {
            started.set_value(std::get<Error>(std::move(bus)).message_);
        }
        g_main_context_pop_thread_default(context_.get());
    }

    // Connection and dispatch context are created before calls and closed before the thread
    // returns.
    std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context_;
    std::unique_ptr<GMainLoop, decltype(&g_main_loop_unref)>       loop_;
    SessionBus        connection_{nullptr, g_object_unref};
    std::thread       thread_;
    std::atomic<bool> host_available_ = true;
    std::atomic<bool> host_fault_     = false;
    // Only the watcher loop consumes its initial simulated registration failures.
    unsigned failures_;
    // Registration callbacks publish the observed unique bus name under this mutex.
    std::mutex              mutex_;
    std::condition_variable registered_;
    std::string             service_;
    unsigned                attempts_ = 0;
};

/**
 * @brief Verifies tray availability, menu events, watcher restart, and final removal.
 */
void CheckTrayOnPrivateBus() {
    const auto backend = CreateBackend();
    Require(
        backend->Query(Capability::SYSTEM_TRAY) == Availability::UNAVAILABLE,
        "The private bus has no desktop watcher before setup");
    auto watcher = std::make_unique<TestWatcher>();
    watcher->SetHostAvailable(false);
    Require(
        backend->Query(Capability::SYSTEM_TRAY) == Availability::UNAVAILABLE,
        "A watcher without a tray host must report the capability unavailable");
    watcher->SetHostAvailable(true);
    watcher->SetHostFault(true);
    Require(
        backend->Query(Capability::SYSTEM_TRAY) == Availability::UNAVAILABLE,
        "A failing watcher probe must report the capability unavailable");
    watcher->SetHostFault(false);
    Require(
        backend->Query(Capability::SYSTEM_TRAY) == Availability::AVAILABLE,
        "The registered private watcher must make the tray available");

    TrayItemOptions options;
    options.tooltip_ = "Test indicator";
    options.menu_    = {
        {41, "Open"},
        {87, "Disabled", false}
    };
    std::promise<TrayEvent> selected;
    std::promise<TrayEvent> activated;
    auto                    received = selected.get_future();
    auto                    pressed  = activated.get_future();
    auto                    item = Value(backend->AddTrayItem(options, [&](const TrayEvent& event) {
        auto& result = event.kind_ == TrayEventKind::MENU_ACTION ? selected : activated;
        result.set_value(event);
    }));
    const auto              service  = watcher->WaitForItem();
    const auto              activate = Call(
        watcher->Connection(),
        service.c_str(),
        kStatusNotifierPath,
        "org.kde.StatusNotifierItem",
        "Activate",
        g_variant_new("(ii)", 0, 0),
        G_VARIANT_TYPE("()"));
    Require(
        activate && pressed.wait_for(2s) == std::future_status::ready &&
            pressed.get().kind_ == TrayEventKind::ACTIVATED,
        "The desktop must be able to activate the tray item");
    const auto click = [&](gint32 id) {
        return Call(
            watcher->Connection(),
            service.c_str(),
            kStatusNotifierMenuPath,
            "com.canonical.dbusmenu",
            "Event",
            g_variant_new("(isvu)", id, "clicked", g_variant_new_string(""), 0U),
            G_VARIANT_TYPE("()"));
    };
    Require(static_cast<bool>(click(2)), "The desktop could not invoke the disabled menu entry");
    Require(
        received.wait_for(40ms) == std::future_status::timeout,
        "A disabled menu entry must not dispatch an action");

    watcher.reset();
    watcher = std::make_unique<TestWatcher>(1);
    Require(
        watcher->WaitForItem() == service,
        "The live tray item must retry registration with a replacement watcher");
    Require(static_cast<bool>(click(1)), "The restarted watcher could not invoke a menu entry");
    Require(
        received.wait_for(2s) == std::future_status::ready, "The enabled action was not delivered");
    const auto event = received.get();
    Require(
        event.kind_ == TrayEventKind::MENU_ACTION && event.menu_id_ == 41,
        "The registered menu ID must be translated to the application's action ID");

    // A timer queued after a failed registration must be removed with the client item.
    watcher.reset();
    watcher = std::make_unique<TestWatcher>(10);
    watcher->WaitForAttempt();
    item.Remove();
    const auto attempts = watcher->Attempts();
    gboolean   alive    = true;
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (alive && std::chrono::steady_clock::now() < deadline) {
        const auto owner = Call(
            watcher->Connection(),
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "NameHasOwner",
            g_variant_new("(s)", service.c_str()),
            G_VARIANT_TYPE("(b)"));
        Require(static_cast<bool>(owner), "Unable to query the closed item connection");
        g_variant_get(owner.get(), "(b)", &alive);
        if (alive) {
            std::this_thread::sleep_for(10ms);
        }
    }
    Require(!alive, "Removing the item must close its private session-bus connection");
    std::this_thread::sleep_for(300ms);
    Require(watcher->Attempts() == attempts, "The removed item retried tray registration");
}

/**
 * @brief Stops and reaps the daemon owned by this test.
 * @param bus Foreground daemon process started for a private socket.
 */
void StopTestBus(GSubprocess* bus) {
    g_subprocess_send_signal(bus, SIGTERM);
    g_subprocess_wait(bus, nullptr, nullptr);
    g_object_unref(bus);
}

using TestBus = std::unique_ptr<GSubprocess, decltype(&StopTestBus)>;

/**
 * @brief Starts a fresh daemon on the test socket and waits for its listening address.
 * @param daemon Absolute path to the daemon binary.
 * @param config Private configuration file that owns the listening address.
 * @return The owned daemon process.
 */
TestBus StartTestBus(const char* daemon, const char* config) {
    const auto configOption = std::string("--config-file=") + config;
    GError*    rawError     = nullptr;
    TestBus    bus(
        g_subprocess_new(
            G_SUBPROCESS_FLAGS_STDOUT_PIPE,
            &rawError,
            daemon,
            configOption.c_str(),
            "--nofork",
            "--nopidfile",
            "--print-address=1",
            nullptr),
        StopTestBus);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(rawError, g_error_free);
    Require(static_cast<bool>(bus), error ? error->message : "Could not start the private bus");
    const std::unique_ptr<GDataInputStream, decltype(&g_object_unref)> output(
        g_data_input_stream_new(g_subprocess_get_stdout_pipe(bus.get())), g_object_unref);
    const std::unique_ptr<char, decltype(&g_free)> address(
        g_data_input_stream_read_line(output.get(), nullptr, nullptr, nullptr), g_free);
    Require(address && *address, "The private daemon did not open the test socket");
    return bus;
}

/**
 * @brief Verifies that an existing item reconnects across daemon restarts and can be removed.
 * @param bus Running private bus to stop and recreate.
 * @param daemon Absolute path to the daemon binary.
 * @param config Private configuration with the stable test socket address.
 */
void CheckTrayAcrossBusRestart(TestBus& bus, const char* daemon, const char* config) {
    const auto              backend = CreateBackend();
    auto                    watcher = std::make_unique<TestWatcher>();
    std::promise<TrayEvent> delivered;
    auto                    action = delivered.get_future();
    TrayItemOptions         options;
    options.tooltip_ = "Bus recovery indicator";
    options.menu_    = {
        {73, "Open"}
    };
    auto item = Value(
        backend->AddTrayItem(options, [&](const TrayEvent& event) { delivered.set_value(event); }));
    watcher->WaitForItem();

    bus.reset();
    watcher.reset();
    Require(
        backend->Query(Capability::SYSTEM_TRAY) == Availability::UNAVAILABLE,
        "Stopping the daemon must take the test tray offline");
    std::this_thread::sleep_for(600ms);
    bus     = StartTestBus(daemon, config);
    watcher = std::make_unique<TestWatcher>(1);
    const auto service =
        watcher->WaitForItem("The original tray did not reconnect to the restarted bus");
    const auto selected = Call(
        watcher->Connection(),
        service.c_str(),
        kStatusNotifierMenuPath,
        "com.canonical.dbusmenu",
        "Event",
        g_variant_new("(isvu)", 1, "clicked", g_variant_new_string(""), 0U),
        G_VARIANT_TYPE("()"));
    Require(
        selected && action.wait_for(2s) == std::future_status::ready,
        "The original handle must receive menu events after reconnecting");
    Require(action.get().menu_id_ == 73, "The reconnected tray must keep its application menu IDs");

    bus.reset();
    watcher.reset();
    item.Remove();
    bus     = StartTestBus(daemon, config);
    watcher = std::make_unique<TestWatcher>();
    std::this_thread::sleep_for(350ms);
    Require(watcher->Attempts() == 0, "An item removed while offline must not register again");
}

}  // namespace

/**
 * @brief Runs protocol checks and re-executes the integration case on a private D-Bus session.
 * @param argc Number of command-line arguments.
 * @param argv Program name and optional private-session marker.
 * @return Zero for success and nonzero for a failed check.
 */
int main(int argc, char** argv) {
    try {
        constexpr char kPrivateBus[] = "NXR_STATUS_NOTIFIER_PRIVATE_BUS";
        if (argc == 4 && std::string_view(argv[1]) == "--private-bus" && g_getenv(kPrivateBus)) {
            auto bus = StartTestBus(argv[2], argv[3]);
            CheckTrayOnPrivateBus();
            CheckTrayAcrossBusRestart(bus, argv[2], argv[3]);
            return 0;
        }

        CheckProtocolValues();
#if defined(NXR_PLATFORM_HAS_TRAY_PIXBUF)
        CheckIconLoading();
#endif
        const std::unique_ptr<char, decltype(&g_free)> daemon(
            g_find_program_in_path("dbus-daemon"), g_free);
        if (!daemon) {
            std::cout << "Private bus integration skipped because dbus-daemon is unavailable\n";
            return 0;
        }
        const auto directory = XOS::Common::TemporaryDirectory::Create();
        Require(static_cast<bool>(directory), "Could not create the private bus directory");
        const auto socket = directory.GetValue().Path() / "bus";
        auto       config = (directory.GetValue().Path() / "bus.conf").string();
        const std::unique_ptr<char, decltype(&g_free)> escaped(
            g_dbus_address_escape_value(socket.c_str()), g_free);
        const auto address = std::string("unix:path=") + escaped.get();
        std::ofstream(config) << "<busconfig><type>session</type><listen>" << address
                              << "</listen><policy context=\"default\"><allow own=\"*\"/>"
                                 "<allow send_destination=\"*\"/><allow receive_sender=\"*\"/>"
                                 "</policy></busconfig>";
        // Run the integration in a new process so its bus never replaces the caller's bus.
        const std::unique_ptr<gchar*, decltype(&g_strfreev)> environment(
            g_environ_setenv(
                g_environ_setenv(g_get_environ(), kPrivateBus, "1", true),
                "DBUS_SESSION_BUS_ADDRESS",
                address.c_str(),
                true),
            g_strfreev);
        char       privateBus[] = "--private-bus";
        gchar*     command[]{argv[0], privateBus, daemon.get(), config.data(), nullptr};
        GError*    rawError = nullptr;
        gint       result   = 0;
        const auto launched = g_spawn_sync(
            nullptr,
            command,
            environment.get(),
            G_SPAWN_DEFAULT,
            nullptr,
            nullptr,
            nullptr,
            nullptr,
            &result,
            &rawError);
        if (launched) {
            if (WIFEXITED(result) && WEXITSTATUS(result) == 0) {
                std::cout << "StatusNotifier protocol and private bus integration passed\n";
                return 0;
            }
            throw std::runtime_error("The private tray integration process failed");
        }
        const std::unique_ptr<GError, decltype(&g_error_free)> error(rawError, g_error_free);
        throw std::runtime_error(error ? error->message : "Private tray integration failed");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#else

#include <iostream>

/**
 * @brief Reports that the optional GIO build dependency was unavailable.
 * @return Zero because no StatusNotifier adapter was configured to test.
 */
int main() {
    std::cout
        << "StatusNotifier tests skipped because Linux tray support is disabled in this build\n";
    return 0;
}

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
