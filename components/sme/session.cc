/**
 * @file session.cc
 * @brief Coordinate admission, message delivery and abandoned lease recovery.
 */

#include "session.h"

#include "platform/wait.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>

namespace XOS::Sme::Detail {

namespace {

/**
 * @brief Process-independent atomic word on naturally aligned shared storage.
 */
using Word = std::atomic_ref<std::uint32_t>;
static_assert(Word::is_always_lock_free && Word::required_alignment <= 4);

/**
 * @brief Reserved owner under the kernel registration lock.
 */
constexpr std::uint32_t kAdmin = kMaxPorts + 1;

/**
 * @brief Encode names reversibly so slashes, case and traversal have no filesystem meaning.
 * @param name Validated logical identity.
 * @param pattern Independent service namespace.
 * @param domain Application namespace.
 * @return Portable ASCII filename.
 * @throws std::bad_alloc When the name cannot be allocated.
 */
std::string FileName(std::string_view name, Pattern pattern, std::uint32_t domain) {
    constexpr char kDigits[] = "0123456789abcdef";
    auto leaf = std::to_string(domain) + "-" + std::to_string(static_cast<unsigned>(pattern)) + "-";
    for (unsigned char ch : name) {
        leaf += kDigits[ch >> 4];
        leaf += kDigits[ch & 15];
    }
    return leaf + ".sme";
}

/**
 * @brief Check admission bounds before any OS resource is created.
 * @param name Logical service name.
 * @param role Endpoint role.
 * @param options Requested policy.
 * @return Whether these settings describe a usable pool.
 */
bool Valid(std::string_view name, Role role, const Options& options) noexcept {
    return !name.empty() && name.size() <= 96 && role <= Role::READER &&
           options.mode_ <= OpenMode::CREATE && options.overflow_ <= Overflow::SKIP &&
           options.slots_ > 0 && options.slots_ <= kMaxSlots && options.depth_ > 0 &&
           options.depth_ <= options.slots_ && options.history_ <= options.depth_ &&
           options.history_ < options.slots_ &&
           (!options.history_ || GetPattern(role) == Pattern::PUBLISH_SUBSCRIBE) &&
           options.max_ports_ > 0 && options.max_ports_ <= kMaxPorts && options.max_loans_ > 0 &&
           options.max_borrows_ > 0 && options.max_borrows_ <= 65535 && options.node_.size() < 64 &&
           options.attributes_.size() < 128 && options.node_.find(char{}) == std::string::npos &&
           options.directory_.find(char{}) == std::string::npos &&
           options.attributes_.find(char{}) == std::string::npos;
}

/**
 * @brief Identify endpoints receiving unsolicited queue items.
 * @param role Port capability.
 * @return True for fanout destinations.
 */
bool IsTarget(Role role) noexcept {
    return role == Role::SUBSCRIBER || role == Role::SERVER || role == Role::LISTENER;
}

}  // namespace

/**
 * @brief Validate layout, register a port and replay any history.
 * @param name User service identity.
 * @param role New port role.
 * @param options Local and service admission bounds.
 * @return Empty status or an admission error.
 * @throws std::bad_alloc On path allocation failure.
 */
std::error_code Session::Attach(std::string_view name, Role role, const Options& options) {
    if (!Valid(name, role, options)) {
        return std::make_error_code(std::errc::invalid_argument);
    }

    /*
     * Check before rounding to cache lines or multiplying untrusted size requests.
     */
    const auto     pattern  = GetPattern(role);
    const auto     capacity = pattern == Pattern::EVENT ? 0 : options.capacity_;
    constexpr auto kLimit   = static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
    if (capacity > (kLimit - sizeof(Control)) / options.slots_ - 63) {
        return std::make_error_code(std::errc::value_too_large);
    }
    stride_           = (capacity + 63) & ~std::size_t(63);
    const auto extent = sizeof(Control) + options.slots_ * stride_;
    if (auto error = region_.Open(
            options.directory_,
            FileName(name, pattern, options.domain_),
            options.mode_ != OpenMode::OPEN)) {
        return error;
    }

    /*
     * On failure the unattached Region closes its descriptor and the kernel releases
     * the administrative lock. Never resize a mapping retained by a live port.
     */
    bool live = false;
    if (region_.Length() >= sizeof(Control)) {
        if (auto error =
                region_.Map(region_.Length() == extent ? extent : sizeof(Control), false)) {
            return error;
        }
        control_             = static_cast<Control*>(region_.Data());
        const auto signature = Word(control_->magic_).load(std::memory_order_acquire);
        if (signature && signature != kMagic) {
            return std::make_error_code(std::errc::protocol_error);
        }
        if (signature == kMagic) {
            if (control_->slots_ > kMaxSlots || !control_->slots_ ||
                control_->max_ports_ > kMaxPorts || !control_->depth_ ||
                control_->depth_ > control_->slots_) {
                return std::make_error_code(std::errc::protocol_error);
            }
            EnterAdmin();
            static_cast<void>(Sweep());
            live = control_->active_ != 0;
        }
    }
    if (!live) {
        if (options.mode_ == OpenMode::OPEN) {
            region_.Remove();
            return std::make_error_code(std::errc::no_such_file_or_directory);
        }
        if (auto error = region_.Map(extent, true)) {
            region_.Remove();
            return error;
        }
        control_             = ::new (region_.Data()) Control{};
        control_->owner_     = kAdmin;
        control_->pattern_   = pattern;
        control_->capacity_  = capacity;
        control_->schema_    = options.schema_;
        control_->slots_     = options.slots_;
        control_->depth_     = options.depth_;
        control_->history_   = options.history_;
        control_->max_ports_ = options.max_ports_;
        control_->overflow_  = options.overflow_;
        std::memcpy(control_->attributes_, options.attributes_.data(), options.attributes_.size());
        Word(control_->magic_).store(kMagic, std::memory_order_release);
    } else if (options.mode_ == OpenMode::CREATE) {
        Leave(true);
        return std::make_error_code(std::errc::file_exists);
    } else if (
        region_.Length() != extent || control_->pattern_ != pattern ||
        control_->capacity_ != capacity || control_->schema_ != options.schema_ ||
        control_->slots_ != options.slots_ || control_->depth_ != options.depth_ ||
        control_->history_ != options.history_ || control_->max_ports_ != options.max_ports_ ||
        control_->overflow_ != options.overflow_ ||
        std::strncmp(control_->attributes_, options.attributes_.c_str(), 128) != 0) {
        Leave(true);
        return std::make_error_code(std::errc::protocol_error);
    }

    /*
     * Assign one generation per lease, even when reusing a departed client's index.
     */
    const auto index = static_cast<std::uint32_t>(std::countr_one(control_->active_));
    if (index >= options.max_ports_ || control_->generation_ == UINT64_MAX) {
        Leave(true);
        return std::make_error_code(std::errc::no_space_on_device);
    }
    if (role == Role::WRITER) {
        for (const auto& member : control_->members_) {
            if (member.id_ && member.role_ == Role::WRITER) {
                Leave(true);
                return std::make_error_code(std::errc::device_or_resource_busy);
            }
        }
    }
    if (auto error = region_.Claim(index)) {
        Leave(true);
        if (!live) {
            region_.Remove();
        }
        return error;
    }
    index_       = index;
    bit_         = 1u << index;
    role_        = role;
    max_loans_   = options.max_loans_;
    max_borrows_ = options.max_borrows_;
    spin_count_  = options.spin_count_;
    auto& member = control_->members_[index];
    member       = {};
    member.id_   = ++control_->generation_;
    member.role_ = role;
    std::memcpy(member.node_, options.node_.data(), options.node_.size());
    control_->active_ |= bit_;
    if (IsTarget(role)) {
        control_->targets_ |= bit_;
    }
    if (role == Role::SUBSCRIBER && control_->history_) {
        for (std::uint32_t i = 0; i < control_->slots_; ++i) {
            auto& cell = control_->cells_[i];
            if (cell.retained_) {
                cell.pending_ |= bit_;
                member.queue_[member.queued_++] = static_cast<std::uint8_t>(i);
            }
        }
        SortQueue(index);
    }
    Leave(true);
    region_.Unlock();
    return {};
}

/**
 * @brief Detach this generation and retire the last service name.
 */
Session::~Session() {
    if (index_ == kMaxPorts || region_.Lock()) {
        return;
    }
    EnterAdmin();
    static_cast<void>(Sweep());
    Erase(index_);
    const bool last = !control_->active_;
    Leave(true);
    if (last) {
        region_.Remove();
    }
    region_.Unlock();
}

/**
 * @brief Acquire the metadata guard with a syscall-free uncontended path.
 */
void Session::Enter() noexcept {
    Word owner(control_->owner_);
    for (unsigned spin = 0;; ++spin) {
        std::uint32_t expected = 0;
        if (owner.load(std::memory_order_relaxed) == 0 &&
            owner.compare_exchange_weak(
                expected, index_ + 1, std::memory_order_acquire, std::memory_order_relaxed)) {
            return;
        }
        if (spin >= 4096) {
            /*
             * Only a kernel lease probe may revoke an apparently stalled owner.
             */
            static_cast<void>(Reclaim());
            spin = 0;
        } else if (spin % 64 == 63) {
            Yield();
        }
    }
}

/**
 * @brief Publish changes and release the guard.
 * @param changed Whether a waiter could now make progress.
 */
void Session::Leave(bool changed) noexcept {
    /*
     * Readers register while holding the guard. Changing the sequence before
     * unlocking closes the gap between checking a predicate and entering sleep.
     */
    bool wake = false;
    if (changed && control_->waiters_) {
        /*
         * A spinning peer needs only the sequence change. The paired sequentially
         * consistent operations here and before sleep avoid missed kernel wakeups.
         */
        Word(control_->epoch_).fetch_add(1);
        wake = Word(control_->parked_).exchange(0) != 0;
    }
    Word(control_->owner_).store(0, std::memory_order_release);
    if (wake) {
        region_.Wake(control_->epoch_);
    }
}

/**
 * @brief Take the guard under the kernel lock, recovering an abandoned owner.
 */
void Session::EnterAdmin() noexcept {
    Word owner(control_->owner_);
    for (;;) {
        auto current = owner.load(std::memory_order_acquire);
        if (current && current <= kMaxPorts && region_.IsAlive(current - 1)) {
            Yield();
            continue;
        }

        /*
         * The kernel lock proves any existing administrative owner has gone.
         * Port numbers cannot be reused until the kernel lock is released.
         */
        if (owner.compare_exchange_strong(current, kAdmin, std::memory_order_acq_rel)) {
            return;
        }
    }
}

/**
 * @brief Clear one registration and all of its leases.
 * @param index Retired port.
 */
void Session::Erase(std::uint32_t index) noexcept {
    const auto bit = 1u << index;
    for (std::uint32_t i = 0; i < control_->slots_; ++i) {
        auto& cell = control_->cells_[i];
        if (cell.writer_ == bit) {
            cell = {};
        } else {
            cell.pending_ &= ~bit;
            cell.readers_ -= cell.pins_[index];
            cell.pins_[index] = 0;
        }
    }
    region_.Drop(index);
    control_->members_[index] = {};
    control_->targets_ &= ~bit;
    control_->active_ &= ~bit;
}

/**
 * @brief Remove abandoned peers while holding both locks and restore counters.
 * @return Number of abandoned registrations.
 */
std::uint32_t Session::Sweep() noexcept {
    std::uint32_t removed = 0;

    /*
     * An interrupted attach or detach can leave a partially initialized record.
     */
    for (std::uint32_t i = 0; i < kMaxPorts; ++i) {
        if (((control_->active_ & (1u << i)) || control_->members_[i].id_) && !region_.IsAlive(i)) {
            Erase(i);
            ++removed;
        }
    }
    Repair();
    return removed;
}

/**
 * @brief Probe kernel leases and repair abandoned state.
 * @return Number of dead ports removed.
 */
std::uint32_t Session::Reclaim() noexcept {
    if (administering_.test_and_set(std::memory_order_acquire)) {
        return 0;
    }
    std::uint32_t count = 0;
    if (!region_.Lock()) {
        EnterAdmin();
        count = Sweep();
        Leave(count != 0);
        region_.Unlock();
    }
    administering_.clear(std::memory_order_release);
    return count;
}

/**
 * @brief Capture attached endpoints.
 * @return Owned discovery snapshot.
 * @throws std::bad_alloc If the snapshot cannot be allocated.
 */
std::vector<Peer> Session::Peers() {
    static_cast<void>(Reclaim());

    /*
     * Copy fixed-size metadata before allocating user-visible strings outside the guard.
     */
    Member members[kMaxPorts];
    Enter();
    std::memcpy(members, control_->members_, sizeof(members));
    Leave(false);
    std::vector<Peer> peers;
    for (const auto& member : members) {
        if (member.id_) {
            peers.push_back(
                {member.id_, member.role_, member.node_, member.queued_, member.dropped_});
        }
    }
    return peers;
}

/**
 * @brief Resolve an index relative to this process's base.
 * @param slot Owned slot.
 * @param size Declared bytes within capacity.
 * @return Direct view borrowed for the lifetime of the lease.
 */
std::span<std::byte> Session::View(std::uint32_t slot, std::size_t size) const noexcept {
    auto* payload = reinterpret_cast<std::byte*>(control_) + sizeof(Control);
    return {payload + slot * stride_, size};
}

/**
 * @brief Release a cancelled loan or one read pin.
 * @param slot Owned slot.
 * @param writing True for a writable loan.
 */
void Session::Release(std::uint32_t slot, bool writing) noexcept {
    Enter();
    auto& cell   = control_->cells_[slot];
    auto& member = control_->members_[index_];
    if (writing) {
        cell.writer_ = 0;
        --member.loans_;
    } else {
        --cell.pins_[index_];
        --cell.readers_;
        --member.borrowed_;
    }
    Leave(true);
}

/**
 * @brief Consume one queue index, preserving order for other in-flight requests.
 * @param index Recipient index.
 * @param request Correlation ID or zero to take the front in constant time.
 * @return Slot index or kMaxSlots when no reply matches.
 */
std::uint32_t Session::Pop(std::uint32_t index, std::uint64_t request) noexcept {
    auto& member = control_->members_[index];
    for (std::uint32_t offset = 0; offset < member.queued_; ++offset) {
        const auto position = (member.head_ + offset) % kMaxSlots;
        const auto slot     = member.queue_[position];
        if (request && control_->cells_[slot].info_.request_ != request) {
            continue;
        }

        /*
         * The normal FIFO path advances the head without shifting any entries.
         * Only a selective client receive can require compacting a prefix.
         */
        for (; offset > 0; --offset) {
            member.queue_[(member.head_ + offset) % kMaxSlots] =
                member.queue_[(member.head_ + offset - 1) % kMaxSlots];
        }
        member.head_ = (member.head_ + 1) % kMaxSlots;
        --member.queued_;
        control_->cells_[slot].pending_ &= ~(1u << index);
        return slot;
    }
    return kMaxSlots;
}

/**
 * @brief Restore FIFO order after rebuilding a queue from retained slot references.
 * @param index Port whose freshly assembled queue starts at zero.
 */
void Session::SortQueue(std::uint32_t index) noexcept {
    auto& member = control_->members_[index];
    if (member.queued_ > 1) {
        std::sort(member.queue_, member.queue_ + member.queued_, [this](auto left, auto right) {
            return control_->cells_[left].info_.sequence_ < control_->cells_[right].info_.sequence_;
        });
    }
}

/**
 * @brief Retire oldest pending references to satisfy a queue limit.
 * @param index Recipient index.
 */
void Session::Trim(std::uint32_t index) noexcept {
    auto& member = control_->members_[index];
    while (member.queued_ > control_->depth_) {
        const auto slot = Pop(index, 0);
        if (slot == kMaxSlots) {
            break;
        }
        ++member.dropped_;
    }
}

/**
 * @brief Apply blackboard replacement or history retention under the guard.
 * @param slot Newly published slot.
 */
void Session::Retain(std::uint32_t slot) noexcept {
    auto& current = control_->cells_[slot];
    if (control_->pattern_ == Pattern::BLACKBOARD) {
        /*
         * Retiring the old revision never clears its read pins.
         */
        current.retained_ = 1;
        for (std::uint32_t i = 0; i < control_->slots_; ++i) {
            auto& candidate = control_->cells_[i];
            if (i != slot && candidate.retained_ && candidate.info_.key_ == current.info_.key_) {
                candidate.retained_ = 0;
            }
        }
    } else if (control_->history_) {
        current.retained_ = 1;
        for (std::uint32_t i = 0; i < control_->slots_; ++i) {
            auto& candidate = control_->cells_[i];
            if (candidate.retained_ &&
                current.info_.sequence_ - candidate.info_.sequence_ >= control_->history_) {
                candidate.retained_ = 0;
            }
        }
    }
}

/**
 * @brief Rebuild derived counters and retention after a process dies during a transaction.
 */
void Session::Repair() noexcept {
    /*
     * The writer bit is the commit marker. Recompute all derived counts from committed
     * slots and surviving leases so a killed process cannot leave a phantom reference.
     */
    control_->targets_ = 0;
    control_->waiters_ = 0;
    for (std::uint32_t i = 0; i < kMaxPorts; ++i) {
        auto& member     = control_->members_[i];
        member.head_     = 0;
        member.queued_   = 0;
        member.loans_    = 0;
        member.borrowed_ = 0;
        control_->waiters_ += member.waiting_;
        if (member.id_ && IsTarget(member.role_)) {
            control_->targets_ |= 1u << i;
        }
    }
    for (std::uint32_t i = 0; i < control_->slots_; ++i) {
        auto& cell = control_->cells_[i];
        if (cell.writer_) {
            ++control_->members_[std::countr_zero(cell.writer_)].loans_;
            continue;
        }
        cell.pending_ &= control_->active_;
        cell.readers_ = 0;
        for (std::uint32_t j = 0; j < kMaxPorts; ++j) {
            auto& member = control_->members_[j];
            if (cell.pending_ & (1u << j)) {
                member.queue_[member.queued_++] = static_cast<std::uint8_t>(i);
            }
            member.borrowed_ += cell.pins_[j];
            cell.readers_ += cell.pins_[j];
        }
        if (!cell.info_.sequence_) {
            continue;
        }
        if (control_->pattern_ == Pattern::BLACKBOARD || control_->history_) {
            /*
             * Only the newest revision per key or the last N publications survive.
             * Count newer committed samples to tolerate gaps from interrupted sends.
             */
            std::uint32_t newer = 0;
            for (std::uint32_t j = 0; j < control_->slots_; ++j) {
                const auto& other = control_->cells_[j];
                if (!other.writer_ && other.info_.sequence_ > cell.info_.sequence_ &&
                    (control_->history_ || other.info_.key_ == cell.info_.key_)) {
                    ++newer;
                }
            }
            cell.retained_ = newer < std::max(1u, control_->history_);
        }
    }
    for (std::uint32_t i = 0; i < kMaxPorts; ++i) {
        SortQueue(i);
        Trim(i);
    }
}

/**
 * @brief Perform one all-or-nothing admission attempt under the guard.
 * @param loan Valid local loan.
 * @param key Message tag.
 * @param request Reply target or null.
 * @return Publication sequence or admission failure.
 */
Result<std::uint64_t>
Session::Route(Loan& loan, std::uint64_t key, const Sample* request) noexcept {
    auto targets = control_->targets_;
    if (request) {
        /*
         * A generation check prevents delivery to another client reusing the same index.
         */
        targets = 0;
        for (std::uint32_t i = 0; i < control_->max_ports_; ++i) {
            if (control_->members_[i].id_ == request->info_.source_) {
                targets = 1u << i;
                break;
            }
        }
        if (!targets) {
            return std::errc::not_connected;
        }
    }
    if (role_ == Role::CLIENT && !targets) {
        return std::errc::not_connected;
    }
    if (control_->sequence_ == UINT64_MAX) {
        return std::errc::value_too_large;
    }

    /*
     * No recipient is changed before the reject policy has admitted the entire broadcast.
     */
    for (auto mask = targets; mask; mask &= mask - 1) {
        const auto index  = std::countr_zero(mask);
        auto&      member = control_->members_[index];
        if (member.queued_ < control_->depth_) {
            continue;
        }
        if (control_->overflow_ == Overflow::REJECT) {
            return std::errc::resource_unavailable_try_again;
        }
        if (control_->overflow_ == Overflow::SKIP) {
            ++member.dropped_;
            targets &= ~(1u << index);
        }
    }
    auto& cell   = control_->cells_[loan.slot_];
    auto& source = control_->members_[index_];
    cell.info_   = {
        ++control_->sequence_,
        source.id_,
        request ? request->info_.sequence_ : 0,
        key,
        loan.info_.size_};
    cell.pending_ = targets;

    /*
     * All payload and header bytes precede the commit marker. The guard then
     * publishes the whole transaction, including retention and queue accounting.
     */
    std::atomic_ref(cell.writer_).store(0, std::memory_order_release);
    --source.loans_;
    Retain(loan.slot_);
    for (auto mask = targets; mask; mask &= mask - 1) {
        const auto index       = std::countr_zero(mask);
        auto&      recipient   = control_->members_[index];
        const auto tail        = (recipient.head_ + recipient.queued_) % kMaxSlots;
        recipient.queue_[tail] = static_cast<std::uint8_t>(loan.slot_);
        if (++recipient.queued_ > control_->depth_) {
            Trim(index);
        }
    }
    return std::uint64_t(cell.info_.sequence_);
}

/**
 * @brief Retry an operation when a resource is temporarily unavailable.
 * @param timeout Maximum wait budget.
 * @param operation Nonthrowing single attempt under the guard.
 * @return Successful result or final error.
 */
template <class Operation>
auto Session::Await(Timeout timeout, Operation&& operation) noexcept {
    using Clock          = std::chrono::steady_clock;
    const auto start     = timeout.count() > 0 ? Clock::now() : Clock::time_point{};
    auto       lastSweep = start;
    Enter();
    for (;;) {
        auto result = operation();
        if (result || result.GetError() != std::errc::resource_unavailable_try_again ||
            timeout.count() <= 0) {
            /*
             * Only publishing, dequeuing and releasing can enable another operation.
             * Reserving a writable slot cannot make space or deliver a message.
             */
            Leave(result && !std::is_same_v<decltype(result), Result<Loan>>);
            return result;
        }
        const auto now = Clock::now();
        if (now - start >= timeout) {
            Leave(false);
            return decltype(result)(std::errc::timed_out);
        }
        if (now - lastSweep >= std::chrono::milliseconds(50)) {
            Leave(false);
            static_cast<void>(Reclaim());
            lastSweep = now;
            Enter();
            continue;
        }

        /*
         * Briefly spin on a read-only cache line for fast peers, then use the OS wait.
         * Periodic retries handle interrupted signals and publishers dying before wakeup.
         */
        ++control_->members_[index_].waiting_;
        ++control_->waiters_;
        std::atomic_ref epoch(control_->epoch_);
        const auto      expected = epoch.load(std::memory_order_relaxed);
        Leave(false);
        for (std::uint32_t i = 0;
             i < spin_count_ && epoch.load(std::memory_order_acquire) == expected;
             ++i) {
            if ((i & 4095u) == 4095u && Clock::now() - start >= timeout) {
                break;
            }
        }
        if (epoch.load(std::memory_order_acquire) == expected) {
            const auto remaining =
                timeout - std::chrono::duration_cast<Timeout>(Clock::now() - start);
            if (remaining.count() > 0) {
                std::atomic_ref(control_->parked_).store(1);
                if (epoch.load() == expected) {
                    region_.Wait(
                        control_->epoch_, expected, std::min(remaining, Timeout(10000000)));
                }
            }
        }
        Enter();
        --control_->waiters_;
        --control_->members_[index_].waiting_;
    }
}

/**
 * @brief Reserve a slot without touching its payload.
 * @param size Logical byte count.
 * @param timeout Relative budget.
 * @return Exclusive loan or failure.
 */
Result<Loan> Session::Borrow(std::size_t size, Timeout timeout) noexcept {
    if (role_ == Role::SUBSCRIBER || role_ == Role::LISTENER || role_ == Role::READER) {
        return std::errc::operation_not_permitted;
    }
    if (size > control_->capacity_) {
        return std::errc::message_size;
    }
    return Await(timeout, [&]() noexcept -> Result<Loan> {
        auto& member = control_->members_[index_];
        if (member.loans_ >= max_loans_) {
            return std::errc::resource_unavailable_try_again;
        }
        for (std::uint32_t n = 0; n < control_->slots_; ++n) {
            const auto slot   = control_->cursor_;
            control_->cursor_ = slot + 1 == control_->slots_ ? 0 : slot + 1;
            auto& cell        = control_->cells_[slot];
            if (cell.writer_ || cell.pending_ || cell.readers_ || cell.retained_) {
                continue;
            }
            cell.writer_ = bit_;
            cell.info_   = {};
            ++member.loans_;
            return Loan(shared_from_this(), slot, Message{0, 0, 0, 0, size});
        }
        return std::errc::resource_unavailable_try_again;
    });
}

/**
 * @brief Route a fully initialized sample and consume its loan on success.
 * @param loan Writable lease from this session.
 * @param key Application metadata.
 * @param timeout Relative budget.
 * @param request Pinned request for a reply, otherwise null.
 * @return Committed sequence or failure.
 */
Result<std::uint64_t>
Session::Commit(Loan& loan, std::uint64_t key, Timeout timeout, const Sample* request) noexcept {
    if (loan.session_.get() != this || (request && request->session_.get() != this)) {
        return std::errc::invalid_argument;
    }
    if ((role_ == Role::SERVER) != (request != nullptr)) {
        return std::errc::operation_not_permitted;
    }
    auto result = Await(timeout, [&]() noexcept { return Route(loan, key, request); });
    if (result) {
        loan.session_.reset();
    }
    return result;
}

/**
 * @brief Pin a message matching a queue or key lookup.
 * @param timeout Relative budget.
 * @param board True for a retained value lookup.
 * @param filter Blackboard key or optional request sequence.
 * @param after Minimum exclusive revision.
 * @return Read lease or failure.
 */
Result<Sample>
Session::Take(Timeout timeout, bool board, std::uint64_t filter, std::uint64_t after) noexcept {
    if (board ? role_ != Role::READER : (!IsTarget(role_) && role_ != Role::CLIENT)) {
        return std::errc::operation_not_permitted;
    }
    if (!board && filter && role_ != Role::CLIENT) {
        return std::errc::invalid_argument;
    }
    return Await(timeout, [&]() noexcept -> Result<Sample> {
        auto& member = control_->members_[index_];
        if (member.borrowed_ >= max_borrows_) {
            return std::errc::resource_unavailable_try_again;
        }
        std::uint32_t slot = kMaxSlots;
        if (board) {
            for (std::uint32_t i = 0; i < control_->slots_; ++i) {
                const auto& cell = control_->cells_[i];
                if (cell.retained_ && cell.info_.key_ == filter && cell.info_.sequence_ > after) {
                    slot = i;
                    break;
                }
            }
        } else if (member.queued_) {
            slot = Pop(index_, filter);
        }
        if (slot == kMaxSlots) {
            return std::errc::resource_unavailable_try_again;
        }
        auto& cell = control_->cells_[slot];
        ++cell.pins_[index_];
        ++cell.readers_;
        ++member.borrowed_;
        return Sample(shared_from_this(), slot, cell.info_);
    });
}

/**
 * @brief Check for an available unfiltered queue item.
 * @return Whether an item can be taken.
 */
bool Session::IsReady() noexcept {
    Enter();
    const auto& member = control_->members_[index_];
    const bool  ready  = member.queued_ && member.borrowed_ < max_borrows_;
    Leave(false);
    return ready;
}

}  // namespace XOS::Sme::Detail
