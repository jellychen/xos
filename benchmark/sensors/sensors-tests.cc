/**
 * @file sensors-tests.cc
 * @brief Exercises discovery, reading, asynchronous lifetime and failure propagation.
 */

#include "test-backend.h"
#include "../../components/sensors/subscription.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

#if !defined(__EMSCRIPTEN__) && !defined(XOS_SENSORS_NO_SCHEDULER)
#include <thread>
#endif

namespace {

using namespace XOS::Sensors;
using namespace std::chrono_literals;
using Pending = Result<std::optional<Reading>>;

/**
 * @brief Aborts the test with the failing source location even in release mode.
 * @param valid Condition under test.
 * @param line Test source line.
 */
void Expect(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Sensor test failed at line %d\n", line);
        std::abort();
    }
}

#define XOS_EXPECT(condition) Expect(static_cast<bool>(condition), __LINE__)

/**
 * @brief Builds a deterministic accelerometer sample.
 * @param x X-axis acceleration in meters per second squared.
 * @return Successful provider result containing the given sample.
 */
Pending Motion(double x) {
    Reading reading;
    reading.value_ = Vector{x, 0.0, 0.0};
    return Pending::Success(std::move(reading));
}

/**
 * @brief Verifies catalog queries alongside typed discovery and permission errors.
 */
void TestDiscovery() {
    Test::TestBackend backend;
    const auto        listed = ListSensors(backend);
    XOS_EXPECT(listed && listed.GetValue().size() == 4);
    const auto exists = HasSensor(Kind::ACCELEROMETER, backend);
    XOS_EXPECT(exists && exists.GetValue());
    const auto missing = HasSensor(Kind::PROXIMITY, backend);
    XOS_EXPECT(missing && !missing.GetValue());
    const auto selected = GetSensorInfo(Kind::ACCELEROMETER, backend);
    XOS_EXPECT(selected && selected.GetValue().id_ == "primary");
    XOS_EXPECT(selected.GetValue().Supports(Feature::AXES_ORIENTATION));
    const auto invalid = HasSensor(Kind::CUSTOM, backend);
    XOS_EXPECT(!invalid && invalid.GetError().code_ == ErrorCode::INVALID_ARGUMENT);

    backend.discover_error_ = Error{ErrorCode::PERMISSION_DENIED, 123};
    const auto denied       = HasSensor(Kind::ACCELEROMETER, backend);
    XOS_EXPECT(!denied && denied.GetError().code_ == ErrorCode::PERMISSION_DENIED);
    XOS_EXPECT(denied.GetError().native_code_ == 123);
}

/**
 * @brief Checks validation, default selection, deduplication, restart and device loss.
 */
void TestSession() {
    Test::TestBackend backend;
    Sensor            sensor(Kind::ACCELEROMETER, backend);

    const auto inactive = sensor.Poll();
    XOS_EXPECT(!inactive && inactive.GetError().code_ == ErrorCode::NOT_RUNNING);

    Options options;
    options.skip_duplicates_     = true;
    options.axes_                = Axes::AUTOMATIC;
    options.orientation_degrees_ = 90;
    XOS_EXPECT(sensor.Start(options));
    XOS_EXPECT(sensor.GetInfo()->id_ == "primary");
    XOS_EXPECT(backend.readers_ == 1);
    const auto busy = sensor.Start();
    XOS_EXPECT(!busy && busy.GetError().code_ == ErrorCode::BUSY);

    const auto first = sensor.Read(0ms);
    XOS_EXPECT(first && first.GetValue().As<Vector>() != nullptr);
    XOS_EXPECT(first.GetValue().As<Vector>()->x_ == 2.0);
    XOS_EXPECT(first.GetValue().As<Vector>()->y_ == -1.0);
    XOS_EXPECT(first.GetValue().timestamp_.count() > 0);
    const auto duplicate = sensor.Read(0ms);
    XOS_EXPECT(!duplicate && duplicate.GetError().code_ == ErrorCode::TIMEOUT);

    XOS_EXPECT(sensor.SetDisplayOrientation(0));
    const auto changed = sensor.Read(0ms);
    XOS_EXPECT(changed && changed.GetValue().As<Vector>()->x_ == 1.0);
    const auto malformed = sensor.Poll();
    XOS_EXPECT(!malformed && malformed.GetError().code_ == ErrorCode::INVALID_READING);
    XOS_EXPECT(sensor.IsRunning());
    const auto disconnected = sensor.Poll();
    XOS_EXPECT(!disconnected && disconnected.GetError().code_ == ErrorCode::DISCONNECTED);
    XOS_EXPECT(disconnected.GetError().native_code_ == 42);
    XOS_EXPECT(!sensor.IsRunning() && backend.readers_ == 0 && sensor.GetLatest() == nullptr);
    XOS_EXPECT(sensor.Start({}, "secondary"));
    const auto other = sensor.Read(0ms);
    XOS_EXPECT(other && other.GetValue().As<Vector>()->x_ == 10.0);
    sensor.Stop();
    sensor.Stop();
    XOS_EXPECT(backend.readers_ == 0);
}

/**
 * @brief Checks batch bounds, callback failures, calibration and custom sensor selection.
 */
void TestReadingOptions() {
    Test::TestBackend backend;
    Sensor            sensor(Kind::TILT, backend);
    Options           options;
    options.buffer_size_ = 2;
    XOS_EXPECT(sensor.Start(options));
    const auto batch = sensor.ReadBatch(0ms);
    XOS_EXPECT(batch && batch.GetValue().size() == 2);
    XOS_EXPECT(sensor.CalibrateTilt());
    const auto calibrated = sensor.Read(0ms);
    XOS_EXPECT(calibrated && calibrated.GetValue().As<Vector>()->y_ == 1.0);
    sensor.Stop();

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    XOS_EXPECT(sensor.SetFilter([](const Reading&) -> bool { throw 1; }));
    XOS_EXPECT(sensor.Start());
    const auto thrown = sensor.Read(0ms);
    XOS_EXPECT(!thrown && thrown.GetError().code_ == ErrorCode::CALLBACK_FAILED);
    XOS_EXPECT(sensor.IsRunning());
    XOS_EXPECT(sensor.SetFilter({}));
#else
    XOS_EXPECT(sensor.Start());
#endif
    XOS_EXPECT(sensor.Watch([](const Reading&) { return false; }, 0ms));

    Sensor custom(Kind::CUSTOM, backend);
    XOS_EXPECT(custom.StartCustom("application"));
    const auto data = custom.Read(0ms);
    XOS_EXPECT(data && data.GetValue().As<std::vector<double>>()->front() == 5.0);
}

/**
 * @brief Verifies that batch scanning preserves accepted samples and reports deferred failures.
 */
void TestPartialBatches() {
    Test::TestBackend backend;
    Sensor            sensor(Kind::ACCELEROMETER, backend);
    Options           options;
    options.buffer_size_     = 4;
    options.skip_duplicates_ = true;
    XOS_EXPECT(sensor.Start(options));

    const auto batch = sensor.ReadBatch(0ms);
    XOS_EXPECT(batch && batch.GetValue().size() == 2);
    XOS_EXPECT(batch.GetValue().back().As<Vector>()->y_ == 3.0);
    const auto invalid = sensor.Poll();
    XOS_EXPECT(!invalid && invalid.GetError().code_ == ErrorCode::INVALID_READING);
    const auto disconnected = sensor.Poll();
    XOS_EXPECT(!disconnected && disconnected.GetError().code_ == ErrorCode::DISCONNECTED);

    backend.next_reading_ = [first = true]() mutable {
        if (std::exchange(first, false)) {
            return Motion(4.0);
        }
        return Pending::Failure({ErrorCode::DISCONNECTED, 43});
    };
    XOS_EXPECT(sensor.Start(options));
    const auto finalBatch = sensor.ReadBatch(0ms);
    XOS_EXPECT(finalBatch && finalBatch.GetValue().size() == 1);
    XOS_EXPECT(!sensor.IsRunning() && backend.readers_ == 0);
    const auto saved = sensor.Poll();
    XOS_EXPECT(!saved && saved.GetError().native_code_ == 43);
    const auto stopped = sensor.Poll();
    XOS_EXPECT(!stopped && stopped.GetError().code_ == ErrorCode::NOT_RUNNING);
}

/**
 * @brief Exercises retryable reads and rejects reentrant reads or configuration changes.
 */
void TestTransientReads() {
    Test::TestBackend backend;
    backend.next_reading_ = [index = 0]() mutable {
        switch (++index) {
        case 1:  return Pending::Failure({ErrorCode::BUSY, 31});
        case 2:  return Pending::Failure({ErrorCode::INVALID_READING});
        default: return Motion(8.0);
        }
    };
    Sensor sensor(Kind::ACCELEROMETER, backend);
    XOS_EXPECT(sensor.Start());
    const auto busy = sensor.Read(0ms);
    XOS_EXPECT(!busy && busy.GetError().CanRetryRead() && busy.GetError().native_code_ == 31);
    XOS_EXPECT(sensor.SetFilter([&sensor](const Reading&) {
        const auto nested      = sensor.Read();
        const auto orientation = sensor.SetDisplayOrientation(90);
        XOS_EXPECT(!nested && nested.GetError().code_ == ErrorCode::BUSY);
        XOS_EXPECT(!orientation && orientation.GetError().code_ == ErrorCode::BUSY);
        return true;
    }));
    const auto recovered = sensor.Read(250ms);
#if defined(XOS_SENSORS_NO_THREADS) && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
    XOS_EXPECT(!recovered && recovered.GetError().code_ == ErrorCode::UNSUPPORTED_FEATURE);
    const auto retried = sensor.Read(0ms);
    XOS_EXPECT(retried && retried.GetValue().As<Vector>()->x_ == 8.0);
#else
    XOS_EXPECT(recovered && recovered.GetValue().As<Vector>()->x_ == 8.0);
#endif
}

#if !defined(__EMSCRIPTEN__) && !defined(XOS_SENSORS_NO_SCHEDULER)
/**
 * @brief Waits for the completion flag without relying on when the error callback returns.
 * @param subscription Open or finishing asynchronous subscription.
 */
void WaitForEnd(const Subscription& subscription) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (subscription.IsRunning() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    XOS_EXPECT(!subscription.IsRunning());
}

/**
 * @brief Ensures asynchronous callbacks and promises deliver terminal outcomes.
 */
void TestAsync() {
    Test::TestBackend    backend;
    std::promise<double> delivered;
    auto                 sample       = delivered.get_future();
    auto                 subscription = Subscribe(
        Kind::ACCELEROMETER,
        [&delivered](const Reading& reading) {
            delivered.set_value(reading.As<Vector>()->x_);
            return false;
        },
        {},
        {},
        250ms,
        backend);
    XOS_EXPECT(subscription);
    XOS_EXPECT(sample.wait_for(2s) == std::future_status::ready && sample.get() == 1.0);
    subscription.GetValue().reset();
    XOS_EXPECT(backend.readers_ == 0);

    backend.open_error_ = Error{ErrorCode::PERMISSION_DENIED, 456};
    std::promise<Error> reported;
    auto                error  = reported.get_future();
    auto                denied = Subscribe(
        Kind::ACCELEROMETER,
        [](const Reading&) { return true; },
        [&reported](const Error& result) { reported.set_value(result); },
        {},
        250ms,
        backend);
    XOS_EXPECT(denied);
    XOS_EXPECT(error.wait_for(2s) == std::future_status::ready);
    XOS_EXPECT(error.get().native_code_ == 456);
    WaitForEnd(*denied.GetValue());
    const auto terminal = denied.GetValue()->GetError();
    XOS_EXPECT(terminal && terminal->native_code_ == 456);
    denied.GetValue().reset();

    backend.open_error_.reset();
    backend.next_reading_ = [first = true]() mutable {
        if (std::exchange(first, false)) {
            return Pending::Failure({ErrorCode::BUSY});
        }
        return Motion(7.0);
    };
    auto recovered = ReadSensorAsync(Kind::ACCELEROMETER, 250ms, {}, backend);
    XOS_EXPECT(recovered.wait_for(2s) == std::future_status::ready);
    const auto reading = recovered.get();
    XOS_EXPECT(reading && reading.GetValue().As<Vector>()->x_ == 7.0);
    XOS_EXPECT(backend.readers_ == 0);
}

/**
 * @brief Checks cancellation while a provider poll is in flight on the worker.
 */
void TestAsyncCancellation() {
    Test::TestBackend  backend;
    std::promise<void> entered;
    std::promise<void> release;
    auto               enteredFuture = entered.get_future();
    auto               releaseFuture = release.get_future();
    backend.next_reading_            = [&] {
        entered.set_value();
        releaseFuture.wait();
        return Motion(3.0);
    };

    std::atomic_int deliveries = 0;
    auto            stream     = Subscribe(
        Kind::ACCELEROMETER,
        [&](const Reading&) {
            ++deliveries;
            return true;
        },
        {},
        {},
        500ms,
        backend);
    XOS_EXPECT(stream);
    XOS_EXPECT(enteredFuture.wait_for(2s) == std::future_status::ready);
    stream.GetValue()->Stop();
    release.set_value();
    WaitForEnd(*stream.GetValue());
    XOS_EXPECT(!stream.GetValue()->GetError() && deliveries == 0 && backend.readers_ == 0);
}

/**
 * @brief Checks that an on-change stream stays active unless an idle timeout is requested.
 */
void TestAsyncInactivity() {
    Test::TestBackend backend;
    backend.next_reading_ = [first = true]() mutable {
        if (std::exchange(first, false)) {
            return Motion(1.0);
        }
        return Pending::Success(std::nullopt);
    };
    std::promise<void> delivered;
    auto               first      = delivered.get_future();
    auto               continuous = Subscribe(
        Kind::ACCELEROMETER,
        [&](const Reading&) {
            delivered.set_value();
            return true;
        },
        {},
        {},
        std::nullopt,
        backend);
    XOS_EXPECT(continuous && first.wait_for(2s) == std::future_status::ready);
    std::this_thread::sleep_for(1100ms);
    XOS_EXPECT(continuous.GetValue()->IsRunning());
    continuous.GetValue()->Stop();
    WaitForEnd(*continuous.GetValue());
    XOS_EXPECT(!continuous.GetValue()->GetError());

    backend.next_reading_ = [first = true]() mutable {
        if (std::exchange(first, false)) {
            return Motion(2.0);
        }
        return Pending::Success(std::nullopt);
    };
    auto finite =
        Subscribe(Kind::ACCELEROMETER, [](const Reading&) { return true; }, {}, {}, 50ms, backend);
    XOS_EXPECT(finite);
    WaitForEnd(*finite.GetValue());
    const auto error = finite.GetValue()->GetError();
    XOS_EXPECT(error && error->code_ == ErrorCode::TIMEOUT && backend.readers_ == 0);
}
#endif

/**
 * @brief Checks a system request on targets that intentionally have no native backend.
 * @tparam T Successful value type.
 * @param result Operation that should fail immediately.
 */
template <class T>
void ExpectUnsupported(const Result<T>& result) {
    XOS_EXPECT(!result && result.GetError().code_ == ErrorCode::UNSUPPORTED_PLATFORM);
}

/**
 * @brief Checks consistent results before opening a device or dispatching a callback.
 */
void TestPlatform() {
    static_assert(noexcept(IsCurrentSystemSupported()));
    Options malformed;
    malformed.buffer_size_ = 0;
    const auto rejected =
        Subscribe(Kind::ACCELEROMETER, [](const Reading&) { return true; }, {}, malformed);
    XOS_EXPECT(!rejected && rejected.GetError().code_ == ErrorCode::INVALID_ARGUMENT);

    auto invalid = ReadSensorAsync(Kind::CUSTOM);
    XOS_EXPECT(invalid.wait_for(0ms) == FutureStatus::ready);
    const auto invalidResult = invalid.get();
    XOS_EXPECT(!invalidResult && invalidResult.GetError().code_ == ErrorCode::INVALID_ARGUMENT);

    const auto support = IsCurrentSystemSupported();
#if defined(_WIN32)
    if (support == XOS::SystemSupport::SUPPORTED) {
        const auto devices = ListSensors();
        if (devices) {
            std::printf("WinRT sensor endpoints: %zu\n", devices.GetValue().size());
            for (const auto& device : devices.GetValue()) {
                XOS_EXPECT(!device.id_.empty());
            }
        } else {
            const auto error = devices.GetError();
            std::printf("WinRT discovery returned %lld\n", static_cast<long long>(error.native_code_));
            XOS_EXPECT(error.code_ != ErrorCode::UNSUPPORTED_PLATFORM);
        }
    } else {
        std::puts("Using portable sensor backend");
    }
#endif
#if defined(XOS_SENSORS_EXPECT_UNSUPPORTED) || defined(__wasi__)
    XOS_EXPECT(support == XOS::SystemSupport::UNSUPPORTED);
#endif
#if defined(XOS_SENSORS_NO_SCHEDULER)
    /*
     * An explicitly supplied provider bypasses platform checks but still needs a scheduler.
     */
    Test::TestBackend backend;
    auto              custom = ReadSensorAsync(Kind::ACCELEROMETER, 0ms, {}, backend);
    const auto        result = custom.get();
    XOS_EXPECT(!result && result.GetError().code_ == ErrorCode::UNSUPPORTED_FEATURE);
    const auto subscription =
        Subscribe(Kind::ACCELEROMETER, [](const Reading&) { return true; }, {}, {}, 0ms, backend);
    XOS_EXPECT(!subscription && subscription.GetError().code_ == ErrorCode::UNSUPPORTED_FEATURE);
#endif
    if (support != XOS::SystemSupport::UNSUPPORTED) {
        return;
    }

    ExpectUnsupported(ListSensors());
    ExpectUnsupported(SystemBackend().Open(SensorInfo{}, {}));
    for (const auto kind : {Kind::LIGHT, Kind::ACCELEROMETER, Kind::TILT}) {
        ExpectUnsupported(HasSensor(kind));
        ExpectUnsupported(GetSensorInfo(kind));
        ExpectUnsupported(CheckSensor(kind, 0ms));
        ExpectUnsupported(ReadSensor(kind, 0ms));

        Sensor sensor(kind);
        ExpectUnsupported(sensor.Start());
        XOS_EXPECT(!sensor.IsRunning());

        /*
         * Neither callback is dispatched for a synchronous launch rejection.
         */
        ExpectUnsupported(Subscribe(
            kind,
            [](const Reading&) {
                XOS_EXPECT(false);
                return false;
            },
            [](const Error&) { XOS_EXPECT(false); }));
        auto pending = ReadSensorAsync(kind);
        XOS_EXPECT(pending.valid() && pending.wait_for(0ms) == FutureStatus::ready);
        auto moved = std::move(pending);
        XOS_EXPECT(!pending.valid());
        ExpectUnsupported(moved.get());
        XOS_EXPECT(!moved.valid());
    }
}

}  // namespace

/**
 * @brief Runs the public API tests without requiring attached hardware.
 * @return Zero after all checks complete.
 */
int main() {
    TestDiscovery();
    TestSession();
    TestReadingOptions();
    TestPartialBatches();
    TestTransientReads();
#if !defined(__EMSCRIPTEN__) && !defined(XOS_SENSORS_NO_SCHEDULER)
    TestAsync();
    TestAsyncCancellation();
    TestAsyncInactivity();
#endif

    TestPlatform();
    return 0;
}
