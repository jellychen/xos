/**
 * @file resident-context.cc
 * @brief Retire device submissions without exposing stale array contents.
 */

#include "resident-context.h"

#include "device-memory.h"
#include "invocation.h"
#include "storage.h"
#include "ir/kernel.h"

#include <array>

#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Queue a logical copy between two distinct resident allocations.
 * @param source Validated input layout.
 * @param target Equal-sized destination with no repeated indices.
 * @throws std::runtime_error On device failure.
 */
void ResidentContext::Copy(const View& source, const View& target) {
    /*
     * This kernel also packs a strided subset for Get and scatters Write
     * into the parent. Only requested values cross the host boundary.
     */
    static const auto     kCopy = Kernel([] {
        const auto input  = Input("source");
        const auto output = Buffer("target");
        const auto lane   = Tid();
        output.Store(lane, input[lane]);
    });
    const std::array      views{source, target};
    const Dispatch        dispatch{target.Size(), {}, {}, target.Shape(), {}, {}, views};
    const Invocation      launch{kCopy, dispatch};
    const std::lock_guard lock(mutex_);
    Retire(false);
    submit_({&launch, 1}, 1);
    ++Storage::Memory(target)->version_;
}

/**
 * @brief Remove finished work in queue order while holding the context lock.
 * @param wait Wait for every submission instead of polling completed ones.
 * @throws std::runtime_error On a deferred device error.
 */
void ResidentContext::Retire(bool wait) {
    /*
     * Keep a failed queue poisoned. Its arrays may contain partial writes
     * and callers must not accidentally consume them on the next read.
     */
    while (!pending_.empty()) {
        /*
         * Bound outstanding command resources even if a producer submits
         * faster than the GPU can finish. Wait only for the oldest entry.
         */
        constexpr std::size_t kMaxPending = 32;
        const bool            block       = wait || pending_.size() >= kMaxPending;
        if (!pending_.front()(block)) {
            if (block) {
                throw std::runtime_error("Device submission did not complete");
            }
            break;
        }
        pending_.pop_front();
    }
}

/**
 * @brief Drain native work before destroying retained queue resources.
 */
ResidentContext::~ResidentContext() {
    /*
     * No other owner can submit work now. Attempt every wait even after
     * device loss. Public Get and Synchronize report failures to callers.
     */
    for (auto& finish : pending_) {
        try {
            (void)finish(true);
        } catch (...) {
            continue;
        }
    }
}

}  // namespace XOS::Parallix::Detail
