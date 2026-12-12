/**
 * @file position.cc
 * @brief Reads positions from GeoClue 2 over a private system D-Bus connection.
 */

#include "../backend.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include <gio/gio.h>

namespace XOS::Location::Detail {
namespace {

/**
 * @brief GeoClue service name, manager path, and positioning interfaces.
 */
constexpr auto kService     = "org.freedesktop.GeoClue2";
constexpr auto kManagerPath = "/org/freedesktop/GeoClue2/Manager";
constexpr auto kManager     = "org.freedesktop.GeoClue2.Manager";
constexpr auto kClient      = "org.freedesktop.GeoClue2.Client";
constexpr auto kFix         = "org.freedesktop.GeoClue2.Location";
constexpr auto kProperties  = "org.freedesktop.DBus.Properties";

/**
 * @brief Interrupts D-Bus work when the caller cancels or the request deadline expires.
 */
class BusCancellation {
public:

    /**
     * @brief Watch the deadline and the caller's cancellation flag.
     * @param deadline Monotonic end of the wait.
     * @param stop Cancellation handle borrowed until destruction.
     */
    BusCancellation(Deadline deadline, const Cancellation& stop)
        : interrupt_([this, deadline, &stop] {
              std::unique_lock lock(mutex_);
              while (!done_) {
                  const auto wake = std::min(
                      deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(10));
                  if (stop.IsCancelled() || Remaining(deadline).count() == 0) {
                      lock.unlock();
                      g_cancellable_cancel(handle_.get());
                      break;
                  }
                  wake_.wait_until(lock, wake, [this] { return done_; });
              }
          }) {
    }

    /**
     * @brief Retire the monitor before destroying the GIO cancellation handle.
     */
    ~BusCancellation() {
        {
            const std::lock_guard lock(mutex_);
            done_ = true;
        }
        wake_.notify_one();
        interrupt_.join();
    }

    /**
     * @brief Borrow the shared GIO cancellation handle.
     * @return Handle valid for this object's lifetime.
     */
    [[nodiscard]] GCancellable* Get() const noexcept {
        return handle_.get();
    }

private:

    /**
     * @brief Native cancellation handle, monitor shutdown flag, and monitoring thread.
     */
    std::unique_ptr<GCancellable, decltype(&g_object_unref)> handle_{
        g_cancellable_new(),
        &g_object_unref};
    std::mutex              mutex_;
    std::condition_variable wake_;
    bool                    done_ = false;
    std::thread             interrupt_;
};

/**
 * @brief Translate transport and GeoClue access failures into public errors.
 * @param error GIO error owned by the caller, possibly null.
 * @return Public failure code.
 */
Error MapError(const GError* error) noexcept {
    if (!error) {
        return Error::PROVIDER_UNAVAILABLE;
    }
    if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)) {
        return Error::UNSUPPORTED;
    }
    if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_AUTH_FAILED) ||
        g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED)) {
        return Error::PERMISSION_DENIED;
    }
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
        g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NO_REPLY)) {
        return Error::TIMED_OUT;
    }
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        return Error::CANCELLED;
    }
    return Error::PROVIDER_UNAVAILABLE;
}

/**
 * @brief Close a private bus connection and release its owned reference.
 * @param bus Private bus connection.
 */
void CloseBus(GDBusConnection* bus) {
    g_dbus_connection_close(bus, nullptr, nullptr, nullptr);
    g_object_unref(bus);
}

/**
 * @brief Private connection whose disconnection releases any GeoClue client.
 */
using Bus = std::unique_ptr<GDBusConnection, decltype(&CloseBus)>;

/**
 * @brief Connect to the system message bus with cancellation enabled.
 * @param cancel Request cancellation observer.
 * @return Owned connection or a transport error.
 */
Common::Result<Bus, Error> OpenBus(GCancellable* cancel) {
    using Result                                           = Common::Result<Bus, Error>;
    GError*                                        failure = nullptr;
    const std::unique_ptr<char, decltype(&g_free)> address(
        g_dbus_address_get_for_bus_sync(G_BUS_TYPE_SYSTEM, cancel, &failure), &g_free);
    if (!address) {
        const std::unique_ptr<GError, decltype(&g_error_free)> error(failure, &g_error_free);
        return Result::Failure(MapError(error.get()));
    }

    Bus bus(
        g_dbus_connection_new_for_address_sync(
            address.get(),
            static_cast<GDBusConnectionFlags>(
                G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION),
            nullptr,
            cancel,
            &failure),
        &CloseBus);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(failure, &g_error_free);
    if (!bus) {
        return Result::Failure(MapError(error.get()));
    }
    return Result::Success(std::move(bus));
}

/**
 * @brief Own a D-Bus tuple result until its values have been read.
 */
using Variant       = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
using VariantResult = Common::Result<Variant, Error>;

/**
 * @brief Distinguish a stopped but activatable GeoClue service from a missing installation.
 * @param bus Borrowed connection on which GeoClue has no current owner.
 * @param deadline End of the original status query budget.
 * @param cancel Cancellation observer for the status query.
 * @return True only when the bus confirms that it cannot start GeoClue.
 */
bool IsServiceMissing(GDBusConnection* bus, Deadline deadline, GCancellable* cancel) {
    const auto wait = Remaining(deadline);
    if (wait.count() == 0) {
        return false;
    }
    const Variant response(
        g_dbus_connection_call_sync(
            bus,
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "ListActivatableNames",
            nullptr,
            G_VARIANT_TYPE("(as)"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START,
            static_cast<int>(wait.count()),
            cancel,
            nullptr),
        &g_variant_unref);
    if (!response) {
        return false;
    }

    /*
     * A service file is enough for D-Bus to launch an idle provider on the next request.
     */
    const Variant names(g_variant_get_child_value(response.get(), 0), &g_variant_unref);
    GVariantIter  iterator;
    g_variant_iter_init(&iterator, names.get());
    const char* name = nullptr;
    while (g_variant_iter_next(&iterator, "&s", &name)) {
        if (g_str_equal(name, kService)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Make a synchronous call covered by the request deadline.
 * @param bus Connection owned by the request.
 * @param path Remote object path.
 * @param interface Remote object interface.
 * @param method Method name.
 * @param args Floating tuple consumed by GIO or this wrapper.
 * @param type Required result type.
 * @param deadline End of the acquisition budget.
 * @param cancel Cancellable shared with the calling thread's interrupt monitor.
 * @param retired Set when the location object disappeared, if supplied.
 * @return Owned reply tuple or the interpreted D-Bus error.
 */
VariantResult Call(
    GDBusConnection*    bus,
    const char*         path,
    const char*         interface,
    const char*         method,
    GVariant*           args,
    const GVariantType* type,
    Deadline            deadline,
    GCancellable*       cancel,
    bool*               retired = nullptr) {
    const auto wait = Remaining(deadline);
    if (wait.count() == 0 || g_cancellable_is_cancelled(cancel)) {
        if (args) {
            g_variant_unref(g_variant_ref_sink(args));
        }
        return VariantResult::Failure(
            g_cancellable_is_cancelled(cancel) ? Error::CANCELLED : Error::TIMED_OUT);
    }
    GError* failure = nullptr;
    Variant response(
        g_dbus_connection_call_sync(
            bus,
            kService,
            path,
            interface,
            method,
            args,
            type,
            G_DBUS_CALL_FLAGS_NONE,
            static_cast<int>(wait.count()),
            cancel,
            &failure),
        &g_variant_unref);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(failure, &g_error_free);
    if (!response) {
        if (retired) {
            *retired = g_error_matches(error.get(), G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_OBJECT) ||
                       g_error_matches(error.get(), G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD);
        }
        return VariantResult::Failure(MapError(error.get()));
    }
    return VariantResult::Success(std::move(response));
}

/**
 * @brief Read and normalize the properties of one GeoClue location object.
 * @param dictionary D-Bus property dictionary borrowed from the server reply.
 * @return Converted position or INVALID_DATA for incomplete required fields.
 */
PositionResult ReadFix(GVariant* dictionary) {
    Position position;
    guint64  seconds = 0;
    guint64  micros  = 0;
    if (!g_variant_lookup(dictionary, "Latitude", "d", &position.latitude_) ||
        !g_variant_lookup(dictionary, "Longitude", "d", &position.longitude_) ||
        !g_variant_lookup(dictionary, "Timestamp", "(tt)", &seconds, &micros) ||
        seconds >= 9'000'000'000 || micros >= 1'000'000 || !IsValidPosition(position)) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    position.timestamp_ = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::seconds(seconds) + std::chrono::microseconds(micros)));

    // GeoClue represents unknown altitude as -DBL_MAX and unknown accuracy/speed/course as -1.
    double value = 0;
    if (g_variant_lookup(dictionary, "Altitude", "d", &value) && std::isfinite(value) &&
        value != -G_MAXDOUBLE) {
        position.altitude_meters_ = value;
    }
    if (g_variant_lookup(dictionary, "Accuracy", "d", &value) && std::isfinite(value) &&
        value >= 0) {
        position.horizontal_accuracy_meters_ = value;
    }
    if (g_variant_lookup(dictionary, "Speed", "d", &value) && std::isfinite(value) && value >= 0) {
        position.speed_meters_per_second_ = value;
    }
    if (g_variant_lookup(dictionary, "Heading", "d", &value) && value >= 0 && value < 360) {
        position.course_degrees_ = value;
    }
    return PositionResult::Success(position);
}

/**
 * @brief Query GeoClue registration and accuracy without activating the service.
 * @param status Runtime snapshot, initially populated with build support.
 * @param deadline End of the caller's budget.
 * @param stop Shared cancellation handle.
 */
void QueryGeoClueStatus(LocationStatus& status, Deadline deadline, const Cancellation& stop) {
    deadline =
        std::min(deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(300));
    const BusCancellation cancel(deadline, stop);
    const auto            bus = OpenBus(cancel.Get());
    if (!bus) {
        return;
    }

    GError*    failure = nullptr;
    const auto wait    = Remaining(deadline);
    if (wait.count() == 0) {
        return;
    }
    const Variant response(
        g_dbus_connection_call_sync(
            bus.GetValue().get(),
            kService,
            kManagerPath,
            kProperties,
            "Get",
            g_variant_new("(ss)", kManager, "AvailableAccuracyLevel"),
            G_VARIANT_TYPE("(v)"),
            G_DBUS_CALL_FLAGS_NO_AUTO_START,
            static_cast<int>(wait.count()),
            cancel.Get(),
            &failure),
        &g_variant_unref);
    const std::unique_ptr<GError, decltype(&g_error_free)> error(failure, &g_error_free);
    if (!response) {
        if ((g_error_matches(error.get(), G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) ||
             g_error_matches(error.get(), G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)) &&
            IsServiceMissing(bus.GetValue().get(), deadline, cancel.Get())) {
            status.support_ = SystemSupport::UNSUPPORTED;
        }
        return;
    }
    GVariant* boxed = nullptr;
    g_variant_get(response.get(), "(v)", &boxed);
    const Variant accuracy(boxed, &g_variant_unref);
    if (g_variant_is_of_type(accuracy.get(), G_VARIANT_TYPE_UINT32) &&
        g_variant_get_uint32(accuracy.get()) > 0) {
        status.services_ = LocationServiceStatus::ENABLED;
    }
}

}  // namespace

/**
 * @brief Open one isolated GeoClue session and wait for an acceptable position.
 * @param options Desktop application identity and accuracy preferences.
 * @param deadline End of the wait, including D-Bus setup.
 * @param stop Shared cancellation handle.
 * @return Latest matching GeoClue location or a service failure.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
    if (!g_utf8_validate(options.desktop_id_.c_str(), -1, nullptr)) {
        return PositionResult::Failure(Error::INVALID_ARGUMENT);
    }

    /*
     * A desktop ID is only meaningful when GeoClue is installed. A status probe does not
     * activate the service or start a permission request.
     */
    if (options.desktop_id_.empty()) {
        LocationStatus status;
        status.support_ = SystemSupport::SUPPORTED;
        QueryGeoClueStatus(status, deadline, stop);
        return PositionResult::Failure(
            status.support_ == SystemSupport::UNSUPPORTED ? Error::UNSUPPORTED
                                                          : Error::INVALID_ARGUMENT);
    }

    const auto            earliest = EarliestFix(options, deadline);
    const BusCancellation cancel(deadline, stop);
    const auto            connected = OpenBus(cancel.Get());
    if (!connected) {
        return PositionResult::Failure(connected.GetError());
    }
    auto*      bus      = connected.GetValue().get();
    const auto acquired = Call(
        bus,
        kManagerPath,
        kManager,
        "GetClient",
        nullptr,
        G_VARIANT_TYPE("(o)"),
        deadline,
        cancel.Get());
    if (!acquired) {
        return PositionResult::Failure(acquired.GetError());
    }
    const char* client = nullptr;
    g_variant_get(acquired.GetValue().get(), "(&o)", &client);
    const auto identified = Call(
        bus,
        client,
        kProperties,
        "Set",
        g_variant_new(
            "(ssv)", kClient, "DesktopId", g_variant_new_string(options.desktop_id_.c_str())),
        G_VARIANT_TYPE_UNIT,
        deadline,
        cancel.Get());
    if (!identified) {
        return PositionResult::Failure(identified.GetError());
    }
    const auto configured = Call(
        bus,
        client,
        kProperties,
        "Set",
        g_variant_new(
            "(ssv)",
            kClient,
            "RequestedAccuracyLevel",
            g_variant_new_uint32(options.high_accuracy_ ? 8 : 6)),
        G_VARIANT_TYPE_UNIT,
        deadline,
        cancel.Get());
    if (!configured) {
        return PositionResult::Failure(configured.GetError());
    }
    const auto started =
        Call(bus, client, kClient, "Start", nullptr, G_VARIANT_TYPE_UNIT, deadline, cancel.Get());
    if (!started) {
        return PositionResult::Failure(started.GetError());
    }

    // Let cancellation wake the polling delay immediately without increasing D-Bus traffic.
    GPollFD                                                                  interrupted{};
    const std::unique_ptr<GCancellable, decltype(&g_cancellable_release_fd)> pollGuard(
        g_cancellable_make_pollfd(cancel.Get(), &interrupted) ? cancel.Get() : nullptr,
        &g_cancellable_release_fd);

    // GeoClue replaces the location object when a new fix arrives.
    std::string previous;
    while (!g_cancellable_is_cancelled(cancel.Get())) {
        const auto current = Call(
            bus,
            client,
            kProperties,
            "Get",
            g_variant_new("(ss)", kClient, "Location"),
            G_VARIANT_TYPE("(v)"),
            deadline,
            cancel.Get());
        if (!current) {
            return PositionResult::Failure(current.GetError());
        }
        GVariant* boxed = nullptr;
        g_variant_get(current.GetValue().get(), "(v)", &boxed);
        const Variant path(boxed, &g_variant_unref);
        if (!g_variant_is_of_type(path.get(), G_VARIANT_TYPE_OBJECT_PATH)) {
            return PositionResult::Failure(Error::INVALID_DATA);
        }
        const char* location = g_variant_get_string(path.get(), nullptr);
        if (location != std::string_view("/") && location != previous) {
            bool       retired    = false;
            const auto properties = Call(
                bus,
                location,
                kProperties,
                "GetAll",
                g_variant_new("(s)", kFix),
                G_VARIANT_TYPE("(a{sv})"),
                deadline,
                cancel.Get(),
                &retired);
            if (properties) {
                previous = location;
                const Variant values(
                    g_variant_get_child_value(properties.GetValue().get(), 0), &g_variant_unref);
                const auto fix = ReadFix(values.get());
                if (!fix || IsUsable(fix.GetValue(), earliest)) {
                    return fix;
                }
            } else if (!retired) {
                return PositionResult::Failure(properties.GetError());
            }
            // A newer fix can remove this object between reading its path and properties.
        }
        if (pollGuard) {
            const auto wait = std::min(Remaining(deadline), std::chrono::milliseconds(100));
            g_poll(&interrupted, 1, static_cast<int>(wait.count()));
        } else {
            std::this_thread::sleep_for(
                std::min(Remaining(deadline), std::chrono::milliseconds(25)));
        }
    }
    return PositionResult::Failure(stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
}

/**
 * @brief Check whether GeoClue is installed and currently has a usable accuracy level.
 * @param status Runtime snapshot. GeoClue has no read-only per-application permission query.
 */
void QuerySystemStatus(LocationStatus& status) {
    QueryGeoClueStatus(status, Deadline::max(), Cancellation{});
}

}  // namespace XOS::Location::Detail
