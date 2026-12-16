/**
 * @file port.cc
 * @brief Expose service operations without platform types.
 */

#include "port.h"

#include "session.h"

#include <cstring>
#include <utility>

namespace XOS::Sme {

/**
 * @brief Attach to a compatible service or create it, according to the selected mode.
 * @param name Logical name of 1 to 96 bytes, including optional slashes.
 * @param role Capability of the new port.
 * @param options Requested bounds and identity. Existing services require matching settings.
 * @return Owning port or a configuration, capacity or OS error.
 * @throws std::bad_alloc If local bookkeeping cannot be allocated.
 */
Result<Port> Port::Open(std::string_view name, Role role, const Options& options) {
    auto session = std::make_shared<Detail::Session>();
    if (auto error = session->Attach(name, role, options)) {
        return error;
    }
    return Port(std::move(session));
}

/**
 * @brief Reserve a writable slot from this port's preallocated pool.
 * @param size Requested payload length in bytes, possibly zero.
 * @param timeout Maximum wait for pool space.
 * @return Exclusive loan, message_size, resource_unavailable_try_again or a wait error.
 */
Result<Loan> Port::Borrow(std::size_t size, Timeout timeout) const noexcept {
    return session_->Borrow(size, timeout);
}

/**
 * @brief Publish a sample, submit a request or replace a blackboard value.
 * @param loan Own loan consumed only on success. All prior byte views then expire.
 * @param key Application tag or blackboard key.
 * @param timeout Maximum wait for queue space.
 * @return Committed sequence or an admission error.
 */
Result<std::uint64_t> Port::Send(Loan&& loan, std::uint64_t key, Timeout timeout) const noexcept {
    return session_->Commit(loan, key, timeout, nullptr);
}

/**
 * @brief Copy text directly into a shared slot and send it without a terminator.
 * @param text Bytes borrowed for this call, embedded zeroes allowed.
 * @param key Optional application tag or blackboard key.
 * @param timeout Total budget for the pool and delivery waits.
 * @return Committed sequence or a delivery error.
 */
Result<std::uint64_t> Port::Send(std::string_view text, std::uint64_t key, Timeout timeout)
    const noexcept {
    return SendCopy(std::as_bytes(std::span(text)), key, timeout);
}

/**
 * @brief Copy an existing payload once into shared storage and send it.
 * @param bytes Source borrowed for this call.
 * @param key Application tag or blackboard key.
 * @param timeout Total wait budget for borrowing and sending.
 * @return Committed sequence or a loan or delivery failure.
 */
Result<std::uint64_t> Port::SendCopy(
    std::span<const std::byte> bytes,
    std::uint64_t              key,
    Timeout                    timeout) const noexcept {
    using Clock      = std::chrono::steady_clock;
    const auto start = timeout.count() > 0 ? Clock::now() : Clock::time_point{};
    auto       loan  = Borrow(bytes.size(), timeout);
    if (!loan) {
        return loan.GetError();
    }
    if (!bytes.empty()) {
        std::memcpy(loan->Bytes().data(), bytes.data(), bytes.size());
    }
    if (timeout.count() > 0) {
        timeout -= std::chrono::duration_cast<Timeout>(Clock::now() - start);
    }
    return Send(std::move(loan).GetValue(), key, timeout);
}

/**
 * @brief Send another reply to the client identified by a borrowed request.
 * @param request Request still pinned by this server.
 * @param loan Reply consumed only on success.
 * @param key Application reply tag.
 * @param timeout Maximum wait for the client's queue.
 * @return Committed sequence or an error, including not_connected for a departed client.
 */
Result<std::uint64_t> Port::Respond(
    const Sample& request,
    Loan&&        loan,
    std::uint64_t key,
    Timeout       timeout) const noexcept {
    return session_->Commit(loan, key, timeout, &request);
}

/**
 * @brief Broadcast a payload-free event from a notifier.
 * @param event Numeric event ID delivered in Message::key_.
 * @param timeout Total wait budget.
 * @return Committed sequence or a delivery failure.
 */
Result<std::uint64_t> Port::Notify(std::uint64_t event, Timeout timeout) const noexcept {
    if (session_->GetRole() != Role::NOTIFIER) {
        return std::errc::operation_not_permitted;
    }
    return SendCopy({}, event, timeout);
}

/**
 * @brief Take the oldest matching queued sample, event, request or reply.
 * @param timeout Maximum wait for a pending sample and free borrow allowance.
 * @param request Client-only response filter. Zero accepts any reply.
 * @return Pinned sample, resource_unavailable_try_again or a wait error.
 */
Result<Sample> Port::Receive(Timeout timeout, std::uint64_t request) const noexcept {
    return session_->Take(timeout, false, request, 0);
}

/**
 * @brief Pin the newest value of a blackboard key without removing it.
 * @param key Entry to inspect.
 * @param timeout Maximum wait for a matching revision.
 * @param after Exclusive lower bound on the returned sequence.
 * @return Pinned value or a lookup or wait error.
 */
Result<Sample> Port::Read(std::uint64_t key, Timeout timeout, std::uint64_t after) const noexcept {
    return session_->Take(timeout, true, key, after);
}

/**
 * @brief Test for unread queue entries and available borrow allowance.
 * @return True if an unfiltered Receive can currently succeed.
 */
bool Port::IsReady() const noexcept {
    return session_->IsReady();
}

/**
 * @brief Reap abandoned leases and inspect attached ports in slot order.
 * @return Owned endpoint snapshots including this port.
 * @throws std::bad_alloc If snapshot allocation fails.
 */
std::vector<Peer> Port::Peers() const {
    return session_->Peers();
}

/**
 * @brief Sweep dead ports and release their pending, borrowed and writable slots.
 * @return Number of reclaimed ports.
 */
std::uint32_t Port::Reclaim() const noexcept {
    return session_->Reclaim();
}

/**
 * @brief Take shared ownership of an attached port.
 * @param session Registered endpoint.
 */
Port::Port(std::shared_ptr<Detail::Session> session) noexcept : session_(std::move(session)) {
}

}  // namespace XOS::Sme
