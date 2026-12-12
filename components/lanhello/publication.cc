/**
 * @file publication.cc
 * @brief Publication status, announcement delivery and withdrawal synchronization.
 */

#include "publication.h"
#include "dns-wire.h"
#include "io-wakeup.h"
#include "network-error.h"
#include "transport.h"

#include <new>
#include <utility>

namespace XOS::LanHello::Detail {

/**
 * @brief Store the device with a deterministic jitter to spread responses over time.
 * @param device Owned service description with a generated instance identifier.
 * @param retryNetwork Whether startup network errors are recoverable.
 */
Publication::Publication(Device&& device, bool retryNetwork)
    : device_(std::move(device)),
      retry_network_(retryNetwork),
      jitter_(
          20 + (static_cast<unsigned char>(device_.id_[0]) * 17 +
                static_cast<unsigned char>(device_.id_[1])) %
                   81) {
}

/**
 * @brief Borrow the immutable service identifier.
 * @return Local DNS-SD instance label.
 */
std::string_view Publication::Id() const noexcept {
    return device_.id_;
}

/**
 * @brief Read the last announced status across threads.
 * @return Zero when publication is healthy.
 */
std::error_code Publication::Error() const {
    std::lock_guard lock(mutex_);
    return error_;
}

/**
 * @brief Request removal and wait for the I/O loop to stop sending records for this device.
 */
void Publication::Stop() {
    stopping_.store(true, std::memory_order_relaxed);
    if (const auto wake = wake_.lock()) {
        wake->Signal();
    }
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return retired_; });
}

/**
 * @brief Wait until the I/O loop accepts or rejects this advertisement.
 * @return First registration result.
 */
std::error_code Publication::WaitForStart() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return startup_.has_value(); });
    return *startup_;
}

/**
 * @brief Publish an update and notify any caller awaiting an initial or terminal status.
 * @param error Error from this send or network operation.
 * @param retired Whether the publication is being removed from the loop.
 */
void Publication::Report(std::error_code error, bool retired) {
    std::lock_guard lock(mutex_);
    error_              = error;
    const bool starting = !startup_;
    if (starting) {
        startup_ = retired ? error : std::error_code{};
    }
    retired_ = retired;
    if (starting || retired) {
        changed_.notify_all();
    }
}

/**
 * @brief Multicast this publication on each active interface.
 * @param sockets Shared multicast transports.
 * @param goodbye Whether to encode zero-TTL withdrawal records.
 * @return Empty status if any link succeeds, otherwise the error that prevented publication.
 */
std::error_code Publication::Send(const std::vector<Transport>& sockets, bool goodbye)
    const noexcept {
    std::error_code error;
    bool            sent = false;
    try {
        for (const auto& socket : sockets) {
            for (const auto& link : socket.Interfaces()) {
                if (const auto status = socket.Send(link, MakeAnswer(device_, link, goodbye))) {
                    RecordNetworkFailure(error, status);
                } else {
                    sent = true;
                }
            }
        }
    } catch (const std::bad_alloc&) {
        error = std::make_error_code(std::errc::not_enough_memory);
    }
    if (sent) {
        return {};
    }
    return error ? error : std::make_error_code(std::errc::network_unreachable);
}

}  // namespace XOS::LanHello::Detail
