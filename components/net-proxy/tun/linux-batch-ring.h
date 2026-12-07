/**
 * @file linux-batch-ring.h
 * @brief Owns an optional single-direction ring for ordered Linux TUN batches.
 */

#ifndef XOS_NET_PROXY_LINUX_BATCH_RING_H
#define XOS_NET_PROXY_LINUX_BATCH_RING_H

#include "virtual-network.h"

#include <memory>

namespace XOS::NetProxy::Detail {

struct LinuxBatchState;

/**
 * @brief Packets accommodated by the bounded native ring.
 */
inline constexpr std::size_t kLinuxBatchCapacity = 32;

/**
 * @brief Registered bytes per packet, including one byte to detect truncation.
 */
inline constexpr std::size_t kLinuxPacketCapacity = kMaximumPacketSize + 1;

/**
 * @brief Submits ordered nonblocking operations using memory owned by this ring.
 * @details Use from one caller at a time. An unsupported ring leaves scalar I/O available.
 */
class LinuxBatchRing final {
public:

    /**
     * @brief Create a ring handle without allocating kernel resources.
     */
    LinuxBatchRing() noexcept;

    /**
     * @brief Release the ring descriptor, mappings and buffer registration.
     */
    ~LinuxBatchRing();

    /**
     * @brief Attempt initialization once.
     * @return True if registered buffers and ordered submission are available.
     */
    [[nodiscard]] bool TryEnable() noexcept;

    /**
     * @brief Get the ring-owned storage for a packet.
     * @param index Slot less than kLinuxBatchCapacity after successful initialization.
     * @param stride Bytes reserved for each slot in this batch.
     * @return Writable registered storage valid until the next operation on this ring.
     */
    [[nodiscard]] std::byte* GetBuffer(std::size_t index, std::size_t stride) const noexcept;

    /**
     * @brief Submit the requested batch and collect its completions before returning.
     * @param descriptor Nonblocking TUN descriptor, borrowed during the call.
     * @param lengths Requested bytes per slot, each at most kLinuxPacketCapacity.
     * @param results Exactly one result per requested slot, indexed by submission position.
     * @param stride Distance between buffers and upper bound on each request length.
     * @param write Use ordered writes that cancel unstarted operations after a failure.
     * @return Success, operation_not_supported without progress, or state_not_recoverable when
     *         the effects of the submission cannot be determined.
     */
    [[nodiscard]] std::error_code Submit(
        int                          descriptor,
        std::span<const std::size_t> lengths,
        std::span<int>               results,
        std::size_t                  stride,
        bool                         write) noexcept;

private:

    /**
     * @brief Holds mappings for an initialized ring, or null if unavailable.
     */
    std::unique_ptr<LinuxBatchState> state_;

    /**
     * @brief Prevents repeated setup attempts on an unsupported or policy-restricted system.
     */
    bool attempted_ = false;
};

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_LINUX_BATCH_RING_H
