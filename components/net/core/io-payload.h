/**
 * @file io-payload.h
 * @brief Bounded storage for payloads retained across protocol operations.
 */

#ifndef NXR_NET_DETAIL_IO_PAYLOAD_H
#define NXR_NET_DETAIL_IO_PAYLOAD_H

#include "error.h"
#include "payload-reservation.h"

#include <string_view>

namespace Net::Detail {

/**
 * @brief Access the shared capacity for buffered protocol uploads and downloads.
 * @return Process-wide backing budget.
 */
inline PayloadBudget& IoPayloadBudget() noexcept {
    static constinit PayloadBudget budget{128 * 1024 * 1024};
    return budget;
}

/**
 * @brief Retains ownership of asynchronous payloads and borrows synchronous inputs.
 */
class IoPayload final {
public:

    /**
     * @brief Borrow bytes until the synchronous call returns.
     * @param bytes Input bytes whose lifetime must extend through the operation.
     */
    explicit IoPayload(std::string_view bytes) noexcept : borrowed_(bytes) {
    }

    /**
     * @brief Copy bytes only after reserving space for the asynchronous operation.
     * @param bytes Borrowed input to copy before returning.
     * @return Owned bytes retaining their reservation.
     * @throws Error If the global protocol payload limit is full.
     */
    static IoPayload Copy(std::string_view bytes) {
        IoPayload data(std::string_view{});
        if (!data.reservation_.TryAdd(bytes.size())) {
            throw Error(ErrorKind::BACKPRESSURE, "Network upload payload budget reached");
        }
        data.owned_.assign(bytes);
        return data;
    }

    /**
     * @brief Borrow the payload held by this operation.
     * @return Input view valid until the operation releases its payload.
     */
    std::string_view View() const noexcept {
        return owned_.empty() ? borrowed_ : std::string_view(owned_);
    }

private:

    /**
     * @brief Input storage for borrowed or owned operation inputs.
     */
    std::string_view borrowed_;
    std::string      owned_;

    /**
     * @brief Capacity held until all owned bytes are released.
     */
    PayloadReservation reservation_{IoPayloadBudget()};
};

}  // namespace Net::Detail

#endif  // NXR_NET_DETAIL_IO_PAYLOAD_H
