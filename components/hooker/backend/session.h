/**
 * @file session.h
 * @brief Coordinates a native worker and its bounded input stream.
 */

#ifndef NXR_HOOKER_BACKEND_SESSION_H
#define NXR_HOOKER_BACKEND_SESSION_H

#include "../hooker.h"

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace XOS::Hooker::Detail {

/**
 * @brief Time between stop checks when a platform event loop is idle.
 */
inline constexpr int kStopIntervalMs = 50;

/**
 * @brief Shared terminal diagnostic used when the caller ends capture.
 */
inline constexpr Error kStopped{ErrorCode::STOPPED, "The input hook was stopped."};

/**
 * @brief Holds the session's producer, consumer, and shutdown state.
 */
class Session final {
public:

    /**
     * @brief Allocate the event ring before installing native hooks.
     * @param options Validated device selection and event capacity.
     * @throws std::bad_alloc If the buffer cannot be allocated.
     */
    explicit Session(const Options& options);

    /**
     * @brief Stop the worker before destroying the buffer and synchronization primitives.
     */
    ~Session();

    /**
     * @brief Launch the worker and wait for it to install its input sources.
     * @return A startup error if installation failed.
     * @throws std::system_error If the worker cannot be launched.
     */
    [[nodiscard]] std::optional<Error> Start();

    /**
     * @brief Report that native input registration has completed.
     */
    void SetReady() noexcept;

    /**
     * @brief Record the terminal result after the backend releases its native resources.
     * @param error Diagnostic returned by the backend.
     */
    void Finish(Error error) noexcept;

    /**
     * @brief Return which devices the worker should install.
     * @return The immutable input selection.
     */
    [[nodiscard]] Devices GetDevices() const noexcept;

    /**
     * @brief Check whether the caller has requested shutdown.
     * @return True once Stop() has begun.
     */
    [[nodiscard]] bool IsStopping() const noexcept;

    /**
     * @brief Add an event to the preallocated ring without invoking application code.
     * @param event Captured input fields. The reception timestamp is filled in here.
     */
    void Publish(Event event) noexcept;

    /**
     * @brief Dequeue an event or surface a timeout, overflow, or terminal error.
     * @param timeout Maximum time to wait, with milliseconds::max() for an indefinite wait.
     * @return The next stream result.
     */
    [[nodiscard]] Common::Result<std::optional<Event>, Error> Next(
        std::chrono::milliseconds timeout);

    /**
     * @brief Wake readers, prevent further publishing, and join the native worker.
     */
    void Stop() noexcept;

private:

    /**
     * @brief Input sources fixed for the lifetime of the session.
     */
    const Devices devices_;
    /**
     * @brief Whether consecutive pending motion may be reduced to its latest position.
     */
    const bool coalesce_motion_;
    /**
     * @brief Fixed-size ring protected by queue_mutex_.
     */
    std::vector<Event> ring_;
    /**
     * @brief Index of the oldest queued event.
     */
    std::size_t head_ = 0;
    /**
     * @brief Number of occupied ring slots.
     */
    std::size_t size_ = 0;
    /**
     * @brief At least one unread event was overwritten.
     */
    bool overflow_ = false;
    /**
     * @brief Native input sources were installed successfully.
     */
    bool ready_ = false;
    /**
     * @brief Native worker exit status, under queue_mutex_.
     */
    std::optional<Error> terminal_;
    /**
     * @brief Stop flag polled by native loops.
     */
    std::atomic<bool> stopping_ = false;
    /**
     * @brief Guards queue contents and condition-variable predicates.
     */
    std::mutex queue_mutex_;
    /**
     * @brief Signals readers and the startup caller.
     */
    std::condition_variable changed_;
    /**
     * @brief Serializes concurrent attempts to join worker_.
     */
    std::mutex stop_mutex_;
    /**
     * @brief Owns platform registrations on its own thread.
     */
    std::thread worker_;
};

/**
 * @brief Install, run, and release one platform's input registrations.
 * @param session Live worker state, borrowed until this function returns.
 * @return The terminal result after native cleanup.
 */
[[nodiscard]] Error Run(Session& session) noexcept;

}  // namespace XOS::Hooker::Detail

#endif  // NXR_HOOKER_BACKEND_SESSION_H
