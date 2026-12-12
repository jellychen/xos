/**
 * @file futex.cc
 * @brief Private and shared word waits, wakeups and scheduler deadlines.
 */

#include "process/futex.h"

#include "abi/futex.h"
#include "abi/syscall.h"
#include "arch/arm64/clock.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/placement.h"
#include "process/ready-queue.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

/**
 * @brief Priority-ordered futex waiters whose keys hash to the same slot.
 */
struct FutexBucket {
    /**
     * @brief First and last waiting thread, null when empty.
     */
    Thread*  first_;
    Thread*  last_;
    unsigned lock_;
};

/**
 * @brief Protects the user-word comparison and matching waiter list as one operation.
 * Only the scheduler takes a second lock for requeue. Workers never nest locks,
 * and no owner may recall a worker while holding a bucket.
 */
class BucketGuard {
public:

    explicit BucketGuard(FutexBucket* bucket) noexcept : bucket_(bucket) {
        if (bucket_) {
            while (__atomic_exchange_n(&bucket_->lock_, 1u, __ATOMIC_ACQUIRE)) {
                while (__atomic_load_n(&bucket_->lock_, __ATOMIC_RELAXED)) {
                    asm volatile("yield");
                }
            }
        }
    }

    ~BucketGuard() noexcept {
        if (bucket_) {
            __atomic_store_n(&bucket_->lock_, 0u, __ATOMIC_RELEASE);
        }
    }

    BucketGuard(const BucketGuard&)            = delete;
    BucketGuard& operator=(const BucketGuard&) = delete;

private:

    FutexBucket* bucket_;
};

constexpr unsigned     kSmallBucketCount = 32;
constinit FutexBucket  g_smallBuckets[kSmallBucketCount]{};
constinit FutexBucket* g_buckets    = g_smallBuckets;
constinit unsigned     g_bucketMask = kSmallBucketCount - 1;

// Four-byte alignment leaves a tag bit for physical instead of process-local keys.
constexpr uintptr_t kSharedKey = 1;

/** @brief Resolves a checked address to a wait key, respecting FUTEX_PRIVATE_FLAG. */
uintptr_t KeyFor(const Process& process, uintptr_t address, bool local) noexcept {
    const uintptr_t physical = local ? 0 : process.space_.SharedByte(address);
    return physical ? physical | kSharedKey : address;
}

/** @brief A queued wait pins a shared frame even if its mapping is removed. */
void AssignKey(Thread& thread, uintptr_t key) noexcept {
    if (key & kSharedKey) {
        RetainPhysicalPage(key & ~(kUserPage - 1));
    }
    if (thread.futex_ & kSharedKey) {
        ReleasePhysicalPage(thread.futex_ & ~(kUserPage - 1));
    }
    thread.futex_ = key;
}

/**
 * @brief Hashes a private virtual word or a shared physical word into the wait table.
 * @param process Owner of the user address, affecting the hash and equality.
 * @param address Four-byte-aligned user address.
 * @return Bucket that may also contain waiters with different keys.
 */
FutexBucket& BucketFor(const Process& process, uintptr_t address) noexcept {
    const uintptr_t owner = (address & kSharedKey) ? 0 : reinterpret_cast<uintptr_t>(&process);
    uint64_t        key   = (address >> 2) ^ (owner * 0x9e3779b97f4a7c15ull);
    key ^= key >> 30;
    key *= 0xbf58476d1ce4e5b9ull;
    key ^= key >> 27;
    key *= 0x94d049bb133111ebull;
    return g_buckets[(key ^ (key >> 31)) & g_bucketMask];
}

/**
 * @brief Inserts a waiter behind older waiters at the same priority.
 * @param bucket Hash bucket for the address and owning process.
 * @param thread Thread whose futex key has been initialized.
 */
void InsertWaiter(FutexBucket& bucket, Thread& thread) noexcept {
    // Ordinary waiters append in constant time. RT waiters pass only lower priorities.
    thread.futex_priority_ = static_cast<unsigned char>(thread.priority_);
    Thread* previous       = bucket.last_;
    while (previous != nullptr && previous->futex_priority_ < thread.futex_priority_) {
        previous = previous->futex_previous_;
    }
    Thread* next           = previous == nullptr ? bucket.first_ : previous->futex_next_;
    thread.futex_previous_ = previous;
    thread.futex_next_     = next;
    if (previous != nullptr) {
        previous->futex_next_ = &thread;
    } else {
        bucket.first_ = &thread;
    }
    if (next != nullptr) {
        next->futex_previous_ = &thread;
    } else {
        bucket.last_ = &thread;
    }
}

/**
 * @brief Detaches a known waiter without changing its saved futex arguments.
 * @param bucket Bucket currently linking the thread.
 * @param thread Linked waiter being removed or requeued.
 */
void DetachWaiter(FutexBucket& bucket, Thread& thread) noexcept {
    if (thread.futex_previous_ != nullptr) {
        thread.futex_previous_->futex_next_ = thread.futex_next_;
    } else {
        bucket.first_ = thread.futex_next_;
    }
    if (thread.futex_next_ != nullptr) {
        thread.futex_next_->futex_previous_ = thread.futex_previous_;
    } else {
        bucket.last_ = thread.futex_previous_;
    }
    thread.futex_previous_ = nullptr;
    thread.futex_next_     = nullptr;
}

/**
 * @brief Wakes matching waiters, then optionally moves later waiters to the second key.
 * @param process Address space defining both private keys.
 * @param address Source futex address.
 * @param wakes Maximum number to wake with a successful wait result.
 * @param mask Bitset matched against each waiter.
 * @param requeue Maximum number to move without making them runnable.
 * @param target Second futex address, used when requeue is nonzero.
 * @param compare Optional compare-requeue arguments, checked with both queues locked.
 * @return Number woken or requeued.
 */
int WakeOrRequeue(
    const Process&  process,
    uintptr_t       address,
    unsigned        wakes,
    uint32_t        mask,
    unsigned        requeue = 0,
    uintptr_t       target  = 0,
    const uint64_t* compare = nullptr) noexcept {
    FutexBucket& source      = BucketFor(process, address);
    FutexBucket& destination = requeue != 0 ? BucketFor(process, target) : source;
    BucketGuard  sourceGuard(&source);
    BucketGuard  targetGuard(&source == &destination ? nullptr : &destination);
    if (compare) {
        uint32_t actual = 0;
        if (!process.space_.ReadFutexWord(compare[0], actual)) {
            return -kFault;
        }
        if (actual != static_cast<uint32_t>(compare[5])) {
            return -kAgain;
        }
    }
    int affected = 0;
    for (Thread* pending = source.first_; pending != nullptr && (wakes != 0 || requeue != 0);) {
        Thread& other = *pending;
        pending       = other.futex_next_;
        if (other.futex_ != address || (!(address & kSharedKey) && other.process_ != &process) ||
            (other.futex_mask_ & mask) == 0) {
            continue;
        }
        if (wakes != 0) {
            --wakes;
            DetachWaiter(source, other);
            AssignKey(other, 0);
            other.futex_mask_ = 0;
            if (other.worker_wait_) {
                // Collection will publish the result once the worker has saved its frame.
                ++affected;
                continue;
            }
            other.frame_.registers_[0] = 0;
            other.parked_call_         = ThreadState::FREE;
            // The waker may immediately park on a reply or release more peers.
            other.local_handoff_ = other.process_ == &process ? Handoff::FUTEX : Handoff::NONE;
            SetThreadState(other, ThreadState::RUNNABLE);
            other.deadline_ = 0;
        } else {
            --requeue;
            AssignKey(other, target);
            if (&destination != &source) {
                DetachWaiter(source, other);
                InsertWaiter(destination, other);
            }
        }
        ++affected;
    }
    return affected;
}

/**
 * @brief Calculates a futex expiry using relative, monotonic absolute or realtime absolute time.
 * @param space Caller address space.
 * @param address User timespec pointer, or zero for an unbounded wait.
 * @param absolute True for FUTEX_WAIT_BITSET.
 * @param realtime True if the compatibility realtime clock flag is set.
 * @param deadline Output expiration counter or zero.
 * @return Zero or a negative ABI error.
 */
int FutexDeadline(
    const AddressSpace& space,
    uintptr_t           address,
    bool                absolute,
    bool                realtime,
    uint64_t&           deadline) noexcept {
    if (address == 0) {
        deadline = 0;
        return 0;
    }
    TimeValue value{};
    if (!space.Read(&value, address, sizeof(value))) {
        return -kFault;
    }
    if (value.seconds_ < 0 || value.nanoseconds_ < 0 ||
        static_cast<uint64_t>(value.nanoseconds_) >= kNanosecondsPerSecond) {
        return -kInvalid;
    }
    if (absolute && realtime) {
        TimeValue now{};
        static_cast<void>(ReadClock(kClockRealtime, false, now));
        if (value.seconds_ < now.seconds_ ||
            (value.seconds_ == now.seconds_ && value.nanoseconds_ <= now.nanoseconds_)) {
            return -kTimedOut;
        }
        value.seconds_ -= now.seconds_;
        value.nanoseconds_ -= now.nanoseconds_;
        if (value.nanoseconds_ < 0) {
            --value.seconds_;
            value.nanoseconds_ += kNanosecondsPerSecond;
        }
        absolute = false;
    }
    if (!ClockDeadline(value, absolute, deadline)) {
        return -kOverflow;
    }
    return deadline <= CounterNow() ? -kTimedOut : 0;
}

}  // namespace

/**
 * @brief Reserves a power-of-two bucket count scaled with the available thread slots.
 * @param capacity Maximum configured threads, including the small fallback.
 */
void InitializeFutexQueues(unsigned capacity) noexcept {
    unsigned count = kSmallBucketCount;
    while (count <= capacity / 2) {
        count *= 2;
    }
    if (count > kSmallBucketCount) {
        if (void* storage = ReserveBootRam(count * sizeof(FutexBucket)); storage != nullptr) {
            g_buckets    = new (storage) FutexBucket[count]{};
            g_bucketMask = count - 1;
        }
    }
}

/**
 * @brief Unlinks a parked wait before another kernel path resolves or discards it.
 * @param thread Thread to unlink if it is waiting on a futex.
 */
void RemoveFutexWait(Thread& thread) noexcept {
    if (thread.futex_mask_ != 0) {
        FutexBucket& bucket = BucketFor(*thread.process_, thread.futex_);
        BucketGuard  guard(&bucket);
        DetachWaiter(bucket, thread);
        AssignKey(thread, 0);
        thread.futex_mask_ = 0;
    }
}

/**
 * @brief Moves an existing futex waiter to its updated scheduler priority.
 * @param thread Thread whose scheduling priority changed.
 */
void ReorderFutexWait(Thread& thread) noexcept {
    if (thread.futex_mask_ != 0) {
        FutexBucket& bucket = BucketFor(*thread.process_, thread.futex_);
        BucketGuard  guard(&bucket);
        DetachWaiter(bucket, thread);
        InsertWaiter(bucket, thread);
    }
}

bool ResidentFutex(const AddressSpace& space, const uint64_t* args) noexcept {
    const unsigned op = args[1] & ~(kFutexPrivate | kFutexRealtime);
    const bool wait = op == kFutexWait || op == kFutexWaitBitset;
    const bool wake = op == kFutexWake || op == kFutexWakeBitset;
    return (args[1] & kFutexPrivate) && (wake || (wait && !args[3])) &&
           space.CanReadDirect(args[0], sizeof(uint32_t));
}

/**
 * @brief Handles private untimed waits and uncontended wakeups on the calling CPU.
 * @details Only CPU 0 changes scheduling state. A wake before collection removes
 * the waiter and clears its mask, leaving the worker's register frame untouched.
 */
bool TryWorkerFutex(Thread& thread, uint64_t* args) noexcept {
    const unsigned op   = args[1] & ~(kFutexPrivate | kFutexRealtime);
    const bool     wait = op == kFutexWait || op == kFutexWaitBitset;
    const bool     wake = op == kFutexWake || op == kFutexWakeBitset;
    if (!(args[1] & kFutexPrivate) || args[0] % 4 ||
        ((args[1] & kFutexRealtime) && op != kFutexWaitBitset) ||
        (!(wait && !args[3]) && !(wake && args[2] <= INT32_MAX))) {
        return false;
    }
    const uint32_t mask    = op == kFutexWaitBitset || op == kFutexWakeBitset
                                 ? static_cast<uint32_t>(args[5])
                                 : UINT32_MAX;
    Process&       process = *thread.process_;
    FutexBucket&   bucket  = BucketFor(process, args[0]);
    BucketGuard    guard(&bucket);
    if (!mask || (wake && bucket.first_)) {
        return false;
    }
    uint32_t actual = 0;
    if (!process.space_.ReadFutexWord(args[0], actual)) {
        // A pending file or compressed leaf is resolved after releasing the
        // bucket and returning to the scheduler. Keep syscall arguments intact.
        return false;
    } else if (wake) {
        args[0] = 0;
    } else if (actual != static_cast<uint32_t>(args[2])) {
        args[0] = -kAgain;
    } else {
        thread.futex_       = args[0];
        thread.futex_mask_  = mask;
        thread.worker_wait_ = true;
        InsertWaiter(bucket, thread);
    }
    return true;
}

/**
 * @brief Performs a scheduler-side compare-and-park, wake or requeue.
 * @param thread Caller and futex address-space owner.
 * @param args Futex arguments, unchanged from EL0.
 * @return Number of affected waiters, negated error, or kParkOnFutex.
 */
int WaitOnFutex(Thread& thread, const uint64_t* args) noexcept {
    const unsigned operation = args[1] & ~(kFutexPrivate | kFutexRealtime);
    const bool     realtime  = (args[1] & kFutexRealtime) != 0;
    if (args[0] % 4 != 0 || (realtime && operation != kFutexWaitBitset)) {
        return -kInvalid;
    }
    Process& process = *thread.process_;
    uint32_t actual  = 0;
    if (!process.space_.ReadFutexWord(args[0], actual)) {
        return -kFault;
    }
    const bool      local  = (args[1] & kFutexPrivate) != 0;
    const uintptr_t key    = KeyFor(process, args[0], local);
    const bool      bitset = operation == kFutexWaitBitset || operation == kFutexWakeBitset;
    const uint32_t  mask   = bitset ? static_cast<uint32_t>(args[5]) : UINT32_MAX;
    if (mask == 0) {
        return -kInvalid;
    }
    switch (operation) {
    case kFutexWait:
    case kFutexWaitBitset: {
        FutexBucket& bucket = BucketFor(process, key);
        BucketGuard  guard(&bucket);
        if (!process.space_.ReadFutexWord(args[0], actual)) {
            return -kFault;
        }
        if (actual != static_cast<uint32_t>(args[2])) {
            return -kAgain;
        }
        uint64_t  deadline = 0;
        const int status   = FutexDeadline(process.space_, args[3], bitset, realtime, deadline);
        if (status != 0) {
            return status;
        }
        AssignKey(thread, key);
        thread.futex_mask_ = mask;
        thread.deadline_   = deadline;
        InsertWaiter(bucket, thread);
        SetThreadState(thread, ThreadState::FUTEX);
        return kParkOnFutex;
    }
    case kFutexWake:
    case kFutexWakeBitset:
        return args[2] <= INT32_MAX ? WakeOrRequeue(process, key, args[2], mask) : -kInvalid;
    case kFutexRequeue:
    case kFutexCompareRequeue: {
        if (args[2] > INT32_MAX || args[3] > INT32_MAX || args[4] % 4 != 0 || args[0] == args[4]) {
            return -kInvalid;
        }
        if (!process.space_.Allows(args[4], 4, MemoryAccess::READ_ONLY)) {
            return -kFault;
        }
        const uintptr_t target = KeyFor(process, args[4], local);
        if (target == key || ((key ^ target) & kSharedKey)) {
            return -kInvalid;
        }
        return WakeOrRequeue(
            process,
            key,
            args[2],
            UINT32_MAX,
            args[3],
            target,
            operation == kFutexCompareRequeue ? args : nullptr);
    }
    default: return -kNotImplemented;
    }
}

/**
 * @brief Wakes one waiter after clearing the exiting thread's TID.
 * @param process Address space containing the word.
 * @param address Cleared user word.
 */
void WakeFutexJoiner(const Process& process, uintptr_t address) noexcept {
    static_cast<void>(WakeOrRequeue(process, address, 1, UINT32_MAX));
}

}  // namespace XOS::MiniOS::Detail
