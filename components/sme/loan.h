/**
 * @file loan.h
 * @brief Own exclusive writable access until successful publication or destruction.
 */

#ifndef XOS_SME_LOAN_H
#define XOS_SME_LOAN_H

#include "message.h"

#include <memory>
#include <span>

namespace XOS::Sme {

namespace Detail {

class Session;
}

/**
 * @brief Own exclusive writable access until successful publication or destruction.
 * @details Move between threads with synchronization. Views expire at release or publication.
 */
class Loan final {
public:

    /**
     * @brief Transfer the lease without moving the payload.
     * @param other Source left empty.
     */
    Loan(Loan&& other) noexcept;

    /**
     * @brief Release any current lease and transfer another.
     * @param other Lease to consume.
     * @return This object.
     */
    Loan& operator=(Loan&& other) noexcept;

    /**
     * @brief Return this lease even after the owning port has been destroyed.
     */
    ~Loan();

    /**
     * @brief Borrow the uninitialized writable range. Initialize every byte before sending.
     * @return Direct shared view, empty after release.
     */
    [[nodiscard]] std::span<std::byte> Bytes() noexcept;

    /**
     * @brief Publish this initialized loan through its originating endpoint.
     * @param key Application tag or blackboard key.
     * @param timeout Maximum wait for queue space.
     * @return Sequence on success, keeping this loan writable on failure.
     */
    [[nodiscard]] Result<std::uint64_t> Send(std::uint64_t key = 0, Timeout timeout = {}) noexcept;

private:

    friend class Detail::Session;

    /**
     * @brief Adopt a slot already reserved under the service guard.
     * @param session Session keeping the port and mapping alive.
     * @param slot Valid pool index.
     * @param info Local message header.
     */
    Loan(
        const std::shared_ptr<Detail::Session>& session,
        std::uint32_t                           slot,
        const Message&                          info) noexcept;

    /**
     * @brief Drop this reference exactly once.
     */
    void Release() noexcept;

    /**
     * @brief Owner of the mapped view, empty after transfer.
     */
    std::shared_ptr<Detail::Session> session_;

    /**
     * @brief Pool index valid while session_ is present.
     */
    std::uint32_t slot_;

    /**
     * @brief Private header snapshot independent of subsequent queue changes.
     */
    Message info_;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_LOAN_H
