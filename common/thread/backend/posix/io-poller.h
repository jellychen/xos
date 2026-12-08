/**
 * @file io-poller.h
 * @brief Internal native readiness collector for the POSIX run loop.
 */

#ifndef COMMON_THREAD_BACKEND_POSIX_IO_POLLER_H
#define COMMON_THREAD_BACKEND_POSIX_IO_POLLER_H

#include "../../../types/result.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>
#include <vector>

#include <poll.h>

namespace XOS::Common::Detail {

/**
 * @brief Readiness keyed by a registration ID that survives descriptor number reuse.
 */
struct IoReadyEvent {
    /**
     * @brief Nonzero watch ID. The internal wake event is consumed by the poller.
     */
    std::uint64_t id_;
    /**
     * @brief Readiness expressed as native poll flags.
     */
    short mask_;
};

/**
 * @brief Waits for descriptor readiness in bounded batches and supports cross-thread wakeups.
 * @details All operations except Wake() run on the constructing thread.
 */
class IoPoller final {
public:

    /**
     * @brief Open a platform event queue and its wake source.
     * @throws std::bad_alloc If poll fallback storage cannot be allocated.
     * @throws std::system_error If the queue or wake source cannot be opened.
     */
    IoPoller();

    /**
     * @brief Disable copying owned descriptors.
     * @param other Poller that would otherwise be copied.
     */
    IoPoller(const IoPoller& other) = delete;

    /**
     * @brief Disable replacing owned descriptors through copy assignment.
     * @param other Poller that would otherwise be copied.
     * @return This poller.
     */
    IoPoller& operator=(const IoPoller& other) = delete;

    /**
     * @brief Close native descriptors after the last producer has stopped.
     */
    ~IoPoller();

    /**
     * @brief Register a borrowed descriptor, falling back to poll if the native queue rejects it.
     * @param id Nonzero registration ID.
     * @param fd Open descriptor owned by the caller.
     * @param mask Read and write poll interest flags.
     * @return True if registered with poll, false if registered with the native queue, or an error.
     * @throws std::bad_alloc If fallback storage cannot be allocated.
     */
    [[nodiscard]] Result<bool, std::error_code> Register(std::uint64_t id, int fd, short mask);

    /**
     * @brief Remove a registration before the owner closes the descriptor.
     * @param fd Registered descriptor.
     * @param mask Interest flags used when registering.
     * @param usesPoll True for a registration using poll fallback.
     */
    void Remove(int fd, short mask, bool usesPoll) noexcept;

    /**
     * @brief Wait for a bounded readiness batch and consume any wake notifications.
     * @param timeoutMs Timeout in milliseconds, or -1 for an indefinite wait.
     * @return Snapshot sorted by registration ID and valid until the next Wait().
     * @throws std::system_error If the system wait fails.
     */
    [[nodiscard]] std::span<const IoReadyEvent> Wait(int timeoutMs);

    /**
     * @brief Interrupt a wait from any thread.
     */
    void Wake() const noexcept;

    /**
     * @brief Borrow the native descriptor for integration with an outer poller.
     * @return Descriptor valid for the lifetime of this poller.
     */
    [[nodiscard]] int GetNativeDescriptor() const noexcept {
        return wait_fd_;
    }

private:

    /**
     * @brief Open the platform event queue and wake source.
     * @throws std::system_error If native resource creation fails.
     */
    void OpenNative();

    /**
     * @brief Add a watch to the native event queue.
     * @param id Nonzero registration ID.
     * @param fd Borrowed watch descriptor.
     * @param mask Poll interest flags.
     * @return Empty error on success, operation_not_supported to request fallback, or a native
     * error.
     */
    std::error_code RegisterNative(std::uint64_t id, int fd, short mask) noexcept;

    /**
     * @brief Remove a watch from the native event queue.
     * @param fd Registered descriptor.
     * @param mask Poll interest flags originally registered.
     */
    void RemoveNative(int fd, short mask) noexcept;

    /**
     * @brief Collect readiness from the native queue and absorb its wake event.
     * @param output Fixed batch storage for ready watches.
     * @param timeoutMs Timeout in milliseconds, or -1 for an indefinite wait.
     * @return Number of ready watches placed in output, or zero on interruption.
     * @throws std::system_error If the native wait fails.
     */
    std::size_t WaitNative(std::span<IoReadyEvent> output, int timeoutMs);

    /**
     * @brief Block on the fallback descriptors and the native queue or wake pipe.
     * @param timeoutMs Timeout in milliseconds, or -1 for an indefinite wait.
     * @return Number of ready events collected into ready_.
     * @throws std::system_error If the poll or native wait fails.
     */
    std::size_t WaitWithPoll(int timeoutMs);

    /**
     * @brief Maximum number of ready items per backend per wait.
     */
    static constexpr std::size_t native_batch_size_ = 64;

    /**
     * @brief Native polling descriptor or the read end of the fallback wake pipe.
     */
    int wait_fd_ = -1;

    /**
     * @brief Separate wake descriptor, or minus one when wait_fd_ also signals wakes.
     */
    int wake_fd_ = -1;

    /**
     * @brief Whether this backend can watch descriptors in addition to its own wake source.
     */
    bool has_native_fds_ = false;

    // Slot zero observes the native queue or pipe. Watch IDs are stored only for extra slots.

    /**
     * @brief Fallback poll descriptors, including the read end of the wake pipe.
     */
    std::vector<pollfd> poll_entries_;

    /**
     * @brief Registration identifiers for the fallback descriptors after the wake slot.
     */
    std::vector<std::uint64_t> poll_ids_;

    /**
     * @brief Next descriptor position considered by fallback dispatch.
     */
    std::size_t poll_cursor_ = 0;

    /**
     * @brief Bounded scratch buffer for native events plus a rotating fallback batch.
     */
    std::array<IoReadyEvent, 2 * native_batch_size_> ready_{};
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_BACKEND_POSIX_IO_POLLER_H
