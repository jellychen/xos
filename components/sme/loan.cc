/**
 * @file loan.cc
 * @brief Manage the lifetime of one mapped loan.
 */

#include "loan.h"

#include "session.h"

#include <utility>

namespace XOS::Sme {

/**
 * @brief Transfer the lease without moving the payload.
 * @param other Source left empty.
 */
Loan::Loan(Loan&& other) noexcept
    : session_(std::move(other.session_)), slot_(other.slot_), info_(other.info_) {
}

/**
 * @brief Release any current lease and transfer another.
 * @param other Lease to consume.
 * @return This object.
 */
Loan& Loan::operator=(Loan&& other) noexcept {
    if (this != &other) {
        Release();
        session_ = std::move(other.session_);
        slot_    = other.slot_;
        info_    = other.info_;
    }
    return *this;
}

/**
 * @brief Return this lease even after the owning port has been destroyed.
 */
Loan::~Loan() {
    Release();
}

/**
 * @brief Borrow the uninitialized writable range. Initialize every byte before sending.
 * @return Direct shared view, empty after release.
 */
std::span<std::byte> Loan::Bytes() noexcept {
    if (!session_) {
        return {};
    }
    return session_->View(slot_, static_cast<std::size_t>(info_.size_));
}

/**
 * @brief Adopt a slot already reserved under the service guard.
 * @param session Session keeping the port and mapping alive.
 * @param slot Valid pool index.
 * @param info Local message header.
 */
Loan::Loan(
    const std::shared_ptr<Detail::Session>& session,
    std::uint32_t                           slot,
    const Message&                          info) noexcept
    : session_(session), slot_(slot), info_(info) {
}

/**
 * @brief Drop this reference exactly once.
 */
void Loan::Release() noexcept {
    if (session_) {
        session_->Release(slot_, true);
        session_.reset();
    }
}

/**
 * @brief Publish this initialized loan through its originating endpoint.
 * @param key Application tag or blackboard key.
 * @param timeout Maximum wait for queue space.
 * @return Sequence on success, keeping this loan writable on failure.
 */
Result<std::uint64_t> Loan::Send(std::uint64_t key, Timeout timeout) noexcept {
    /*
     * This loan can be the last owner after the caller has closed the port.
     */
    const auto keepAlive = session_;
    if (!keepAlive) {
        return std::errc::invalid_argument;
    }
    return keepAlive->Commit(*this, key, timeout, nullptr);
}

}  // namespace XOS::Sme
