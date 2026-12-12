/**
 * @file subscription.h
 * @brief Provides asynchronous readings through callbacks and a C++ future.
 */

#ifndef XOS_SENSORS_SUBSCRIPTION_H
#define XOS_SENSORS_SUBSCRIPTION_H

#include "reading-future.h"
#include "sensor.h"

#include <optional>

namespace XOS::Sensors {

namespace Detail {
struct SubscriptionState;
}

/**
 * @brief Owns an asynchronous stream of readings.
 * @details Native callbacks run serially on a worker thread by default. iPhone proximity uses
 * the main thread and browser callbacks use the event loop. Keep the handle alive while needed.
 */
class Subscription final {
public:

    /**
     * @brief Receives the terminal error for an asynchronous stream.
     * @details The error reference is only valid during the call.
     */
    using ErrorCallback = std::function<void(const Error&)>;

    /**
     * @brief Requests cancellation and waits for worker-thread delivery to stop.
     * @details Destruction from a callback does not wait for that callback to return.
     */
    ~Subscription();

    /**
     * @brief Requests cancellation. Safe to call from a callback or concurrently with delivery.
     */
    void Stop() noexcept;

    /**
     * @brief Reports whether startup or sample delivery is still in progress.
     * @return False after the stream has closed and finished invoking its callbacks.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

    /**
     * @brief Retrieves the final diagnostic from any thread after the subscription ends.
     * @return The terminal error, or empty during delivery, normal completion or cancellation.
     */
    [[nodiscard]] std::optional<Error> GetError() const noexcept;

private:

    friend Result<std::unique_ptr<Subscription>> Subscribe(
        Kind,
        const Sensor::Callback&,
        const ErrorCallback&,
        const Options&,
        std::optional<std::chrono::milliseconds>,
        const Backend&);

    /**
     * @brief Takes an ownership reference to an asynchronous operation.
     * @param state Launch state retained by the execution context.
     */
    explicit Subscription(std::shared_ptr<Detail::SubscriptionState> state) noexcept;

    /**
     * @brief Shared lifetime with the scheduled delivery work.
     */
    std::shared_ptr<Detail::SubscriptionState> state_;
};

/**
 * @brief Starts delivering sensor readings asynchronously.
 * @param kind Kind of default endpoint to open.
 * @param onReading Callback returning true to continue or false to finish successfully.
 * @param onError Optional terminal error callback, including device open failures.
 * @param options Requested settings for the stream.
 * @param timeout Optional limit on waiting for the first and each subsequent reading, up to
 * 24 hours. When omitted, the subscription waits one second for the first reading and stays active
 * through subsequent periods of silence.
 * @param backend Borrowed provider that must outlive the operation. Defaults to the OS provider.
 * @return A handle to retain until finished, or an immediate validation or launch error.
 * @details A missing system provider returns UNSUPPORTED_PLATFORM without invoking callbacks.
 */
[[nodiscard]] Result<std::unique_ptr<Subscription>> Subscribe(
    Kind                                     kind,
    const Sensor::Callback&                  onReading,
    const Subscription::ErrorCallback&       onError = {},
    const Options&                           options = {},
    std::optional<std::chrono::milliseconds> timeout = std::nullopt,
    const Backend&                           backend = SystemBackend());

/**
 * @brief Delivers one sensor reading through a future.
 * @param kind Kind of default sensor to open.
 * @param timeout Maximum wait after opening, up to 24 hours.
 * @param options Requested configuration.
 * @param backend Borrowed provider that must outlive completion, even if the future is discarded.
 * @return A standard future where available, otherwise an immediately readable error.
 * @details Missing system providers return UNSUPPORTED_PLATFORM without scheduling work.
 * @throws std::bad_alloc If the future state cannot be allocated.
 * @details In a browser or for iPhone proximity on the main thread, only call get when ready
 * so the event loop can continue delivering data.
 */
[[nodiscard]] ReadingFuture ReadSensorAsync(
    Kind                      kind,
    std::chrono::milliseconds timeout = std::chrono::seconds(1),
    const Options&            options = {},
    const Backend&            backend = SystemBackend());

}  // namespace XOS::Sensors

#endif
