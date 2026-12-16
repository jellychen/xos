/**
 * @file port.h
 * @brief Opens named services and routes zero-copy messages.
 */

#ifndef XOS_SME_PORT_H
#define XOS_SME_PORT_H

#include "loan.h"
#include "options.h"
#include "peer.h"
#include "sample.h"

#include <string_view>
#include <vector>

namespace XOS::Sme {

/**
 * @brief Join a service with one role through Open(). Copies share one endpoint and its queue.
 * @details Independent operations are synchronized. Do not concurrently modify a single loan,
 *          sample or port handle. After fork, exec before using the library in the child.
 *          All processes sharing a service must be mutually trusted.
 */
class Port final {
public:

    /**
     * @brief Attach to a compatible service or create it, according to the selected mode.
     * @param name Logical name of 1 to 96 bytes, including optional slashes.
     * @param role Capability of the new port.
     * @param options Requested bounds and identity. Existing services require matching settings.
     * @return Owning port or a configuration, capacity or OS error.
     * @throws std::bad_alloc If local bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<Port>
    Open(std::string_view name, Role role, const Options& options = {});

    /**
     * @brief Reserve a writable slot from this port's preallocated pool.
     * @param size Requested payload length in bytes, possibly zero.
     * @param timeout Maximum wait for pool space.
     * @return Exclusive loan, message_size, resource_unavailable_try_again or a wait error.
     */
    [[nodiscard]] Result<Loan> Borrow(std::size_t size, Timeout timeout = {}) const noexcept;

    /**
     * @brief Publish a sample, submit a request or replace a blackboard value.
     * @param loan Own loan consumed only on success. All prior byte views then expire.
     * @param key Application tag or blackboard key.
     * @param timeout Maximum wait for queue space.
     * @return Committed sequence or an admission error.
     */
    [[nodiscard]] Result<std::uint64_t>
    Send(Loan&& loan, std::uint64_t key = 0, Timeout timeout = {}) const noexcept;

    /**
     * @brief Copy text directly into a shared slot and send it without a terminator.
     * @param text Bytes borrowed for this call, embedded zeroes allowed.
     * @param key Optional application tag or blackboard key.
     * @param timeout Total budget for the pool and delivery waits.
     * @return Committed sequence or a delivery error.
     */
    [[nodiscard]] Result<std::uint64_t>
    Send(std::string_view text, std::uint64_t key = 0, Timeout timeout = {}) const noexcept;

    /**
     * @brief Copy an existing payload once into shared storage and send it.
     * @param bytes Source borrowed for this call.
     * @param key Application tag or blackboard key.
     * @param timeout Total wait budget for borrowing and sending.
     * @return Committed sequence or a loan or delivery failure.
     */
    [[nodiscard]] Result<std::uint64_t> SendCopy(
        std::span<const std::byte> bytes,
        std::uint64_t              key     = 0,
        Timeout                    timeout = {}) const noexcept;

    /**
     * @brief Send another reply to the client identified by a borrowed request.
     * @param request Request still pinned by this server.
     * @param loan Reply consumed only on success.
     * @param key Application reply tag.
     * @param timeout Maximum wait for the client's queue.
     * @return Committed sequence or an error, including not_connected for a departed client.
     */
    [[nodiscard]] Result<std::uint64_t> Respond(
        const Sample& request,
        Loan&&        loan,
        std::uint64_t key     = 0,
        Timeout       timeout = {}) const noexcept;

    /**
     * @brief Broadcast a payload-free event from a notifier.
     * @param event Numeric event ID delivered in Message::key_.
     * @param timeout Total wait budget.
     * @return Committed sequence or a delivery failure.
     */
    [[nodiscard]] Result<std::uint64_t> Notify(std::uint64_t event, Timeout timeout = {})
        const noexcept;

    /**
     * @brief Take the oldest matching queued sample, event, request or reply.
     * @param timeout Maximum wait for a pending sample and free borrow allowance.
     * @param request Client-only response filter. Zero accepts any reply.
     * @return Pinned sample, resource_unavailable_try_again or a wait error.
     */
    [[nodiscard]] Result<Sample> Receive(Timeout timeout = {}, std::uint64_t request = 0)
        const noexcept;

    /**
     * @brief Pin the newest value of a blackboard key without removing it.
     * @param key Entry to inspect.
     * @param timeout Maximum wait for a matching revision.
     * @param after Exclusive lower bound on the returned sequence.
     * @return Pinned value or a lookup or wait error.
     */
    [[nodiscard]] Result<Sample>
    Read(std::uint64_t key, Timeout timeout = {}, std::uint64_t after = 0) const noexcept;

    /**
     * @brief Test for unread queue entries and available borrow allowance.
     * @return True if an unfiltered Receive can currently succeed.
     */
    [[nodiscard]] bool IsReady() const noexcept;

    /**
     * @brief Reap abandoned leases and inspect attached ports in slot order.
     * @return Owned endpoint snapshots including this port.
     * @throws std::bad_alloc If snapshot allocation fails.
     */
    [[nodiscard]] std::vector<Peer> Peers() const;

    /**
     * @brief Sweep dead ports and release their pending, borrowed and writable slots.
     * @return Number of reclaimed ports.
     */
    [[nodiscard]] std::uint32_t Reclaim() const noexcept;

private:

    /**
     * @brief Take shared ownership of an attached port.
     * @param session Registered endpoint.
     */
    explicit Port(std::shared_ptr<Detail::Session> session) noexcept;

    /**
     * @brief Keep the endpoint live through loans and samples.
     */
    std::shared_ptr<Detail::Session> session_;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_PORT_H
