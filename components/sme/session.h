/**
 * @file session.h
 * @brief Manage shared coordination and direct payload access for one endpoint.
 */

#ifndef XOS_SME_SESSION_H
#define XOS_SME_SESSION_H

#include "control.h"
#include "platform/region.h"
#include "port.h"

#include <atomic>

namespace XOS::Sme::Detail {

/**
 * @brief Keep native resources alive until the final port, sample and loan are gone.
 * @details Acquisition order is local administration, kernel lease table, shared guard.
 *          Payload access never holds any of these locks.
 */
class Session final : public std::enable_shared_from_this<Session> {
public:

    /**
     * @brief Detach this generation and retire the last service name.
     */
    ~Session();

    /**
     * @brief Validate layout, register a port and replay any history.
     * @param name User service identity.
     * @param role New port role.
     * @param options Local and service admission bounds.
     * @return Empty status or an admission error.
     * @throws std::bad_alloc On path allocation failure.
     */
    [[nodiscard]] std::error_code Attach(std::string_view name, Role role, const Options& options);

    /**
     * @brief Resolve an index relative to this process's base.
     * @param slot Owned slot.
     * @param size Declared bytes within capacity.
     * @return Direct view borrowed for the lifetime of the lease.
     */
    [[nodiscard]] std::span<std::byte> View(std::uint32_t slot, std::size_t size) const noexcept;

    /**
     * @brief Release a cancelled loan or one read pin.
     * @param slot Owned slot.
     * @param writing True for a writable loan.
     */
    void Release(std::uint32_t slot, bool writing) noexcept;

    /**
     * @brief Reserve a slot without touching its payload.
     * @param size Logical byte count.
     * @param timeout Relative budget.
     * @return Exclusive loan or failure.
     */
    [[nodiscard]] Result<Loan> Borrow(std::size_t size, Timeout timeout) noexcept;

    /**
     * @brief Route a fully initialized sample and consume its loan on success.
     * @param loan Writable lease from this session.
     * @param key Application metadata.
     * @param timeout Relative budget.
     * @param request Pinned request for a reply, otherwise null.
     * @return Committed sequence or failure.
     */
    [[nodiscard]] Result<std::uint64_t>
    Commit(Loan& loan, std::uint64_t key, Timeout timeout, const Sample* request) noexcept;

    /**
     * @brief Pin a message matching a queue or key lookup.
     * @param timeout Relative budget.
     * @param board True for a retained value lookup.
     * @param filter Blackboard key or optional request sequence.
     * @param after Minimum exclusive revision.
     * @return Read lease or failure.
     */
    [[nodiscard]] Result<Sample>
    Take(Timeout timeout, bool board, std::uint64_t filter, std::uint64_t after) noexcept;

    /**
     * @brief Check for an available unfiltered queue item.
     * @return Whether an item can be taken.
     */
    [[nodiscard]] bool IsReady() noexcept;

    /**
     * @brief Capture attached endpoints.
     * @return Owned discovery snapshot.
     * @throws std::bad_alloc If the snapshot cannot be allocated.
     */
    [[nodiscard]] std::vector<Peer> Peers();

    /**
     * @brief Probe kernel leases and repair abandoned state.
     * @return Number of dead ports removed.
     */
    [[nodiscard]] std::uint32_t Reclaim() noexcept;

    /**
     * @brief Inspect this session's fixed capability.
     * @return Role selected at attach.
     */
    [[nodiscard]] Role GetRole() const noexcept {
        return role_;
    }

private:

    /**
     * @brief Acquire the metadata guard with a syscall-free uncontended path.
     */
    void Enter() noexcept;

    /**
     * @brief Publish changes and release the guard.
     * @param changed Whether a waiter could now make progress.
     */
    void Leave(bool changed) noexcept;

    /**
     * @brief Take the guard under the kernel lock, recovering an abandoned owner.
     */
    void EnterAdmin() noexcept;

    /**
     * @brief Remove abandoned peers while holding both locks and restore counters.
     * @return Number of abandoned registrations.
     */
    [[nodiscard]] std::uint32_t Sweep() noexcept;

    /**
     * @brief Clear one registration and all of its leases.
     * @param index Retired port.
     */
    void Erase(std::uint32_t index) noexcept;

    /**
     * @brief Rebuild derived counters and retention after a process dies during a transaction.
     */
    void Repair() noexcept;

    /**
     * @brief Apply blackboard replacement or history retention under the guard.
     * @param slot Newly published slot.
     */
    void Retain(std::uint32_t slot) noexcept;

    /**
     * @brief Consume one queue index, preserving order for other in-flight requests.
     * @param index Recipient index.
     * @param request Correlation ID or zero to take the front in constant time.
     * @return Slot index or kMaxSlots when no reply matches.
     */
    [[nodiscard]] std::uint32_t Pop(std::uint32_t index, std::uint64_t request) noexcept;

    /**
     * @brief Restore FIFO order after rebuilding a queue from retained slot references.
     * @param index Port whose freshly assembled queue starts at zero.
     */
    void SortQueue(std::uint32_t index) noexcept;

    /**
     * @brief Retire oldest pending references to satisfy a queue limit.
     * @param index Recipient index.
     */
    void Trim(std::uint32_t index) noexcept;

    /**
     * @brief Perform one all-or-nothing admission attempt under the guard.
     * @param loan Valid local loan.
     * @param key Message tag.
     * @param request Reply target or null.
     * @return Publication sequence or admission failure.
     */
    [[nodiscard]] Result<std::uint64_t>
    Route(Loan& loan, std::uint64_t key, const Sample* request) noexcept;

    /**
     * @brief Retry an operation when a resource is temporarily unavailable.
     * @param timeout Maximum wait budget.
     * @param operation Nonthrowing single attempt under the guard.
     * @return Successful result or final error.
     */
    template <class Operation>
    auto Await(Timeout timeout, Operation&& operation) noexcept;

    /**
     * @brief View and crash-released native resources.
     */
    Region region_;

    /**
     * @brief Mapped service header while attached.
     */
    Control* control_ = nullptr;

    /**
     * @brief Cache-aligned payload stride in bytes.
     */
    std::size_t stride_ = 0;

    /**
     * @brief Registered port index or detached sentinel.
     */
    std::uint32_t index_ = kMaxPorts;

    /**
     * @brief Port membership bit.
     */
    std::uint32_t bit_ = 0;

    /**
     * @brief Local limit on outstanding writes.
     */
    std::uint32_t max_loans_ = 0;

    /**
     * @brief Local limit on outstanding reads.
     */
    std::uint32_t max_borrows_ = 0;

    /**
     * @brief Local busy-wait budget before a kernel wait.
     */
    std::uint32_t spin_count_ = 0;

    /**
     * @brief Immutable local capability.
     */
    Role role_ = Role::PUBLISHER;

    /**
     * @brief Serialize access to this handle's kernel lock across local threads.
     */
    std::atomic_flag administering_ = ATOMIC_FLAG_INIT;
};

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_SESSION_H
