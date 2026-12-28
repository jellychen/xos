/**
 * @file program-cache.h
 * @brief Reuse compiled graphs within one device context.
 */

#ifndef PARALLIX_CORE_PROGRAM_CACHE_H
#define PARALLIX_CORE_PROGRAM_CACHE_H

#include "dispatch.h"
#include "ir/recording.h"

#include <algorithm>
#include <list>
#include <mutex>
#include <utility>

namespace XOS::Parallix::Detail {

/**
 * @brief Retain a bounded set of native programs for one executor. The program
 * type must retain its native dependencies when copied into an active launch.
 */
template <typename Program>
class ProgramCache final {
public:

    /**
     * @brief Compile the appropriate addressing path on a cache miss only.
     * @param kernel Logical program.
     * @param dispatch Validated array bindings, never retained.
     * @param compile Synchronous compiler accepting a device program.
     * @return Retained device executable.
     * @throws std::runtime_error For compilation failure.
     */
    template <typename Factory>
    [[nodiscard]] Program Get(const Kernel& kernel, const Dispatch& dispatch, Factory&& compile) {
        /*
         * Dense inputs at least as large as the launch can use direct lane
         * addressing. Shape and stride changes never specialize individual sizes.
         */
        const auto views = std::ranges::any_of(dispatch.views_, [&](const View& view) {
            return view.Offset() || !view.IsContiguous() || view.Size() < dispatch.count_;
        });
        const bool tail  = kernel.HasCollectives() && dispatch.count_ % kernel.BlockSize();
        return Get(
            kernel,
            [&] {
                const auto build = [&](const Kernel& program) {
                    return views ? compile(Recording::LowerViews(program)) : compile(program);
                };
                return tail ? build(Recording::MaskTail(kernel)) : build(kernel);
            },
            views,
            tail);
    }

    /**
     * @brief Return a retained native program, building it once on a miss.
     * @param kernel Checked extension-free graph. Runtime data is never retained.
     * @param compile Synchronous factory called under the cache lock.
     * @param tail Whether inactive physical lanes require masked array access.
     * @param views Whether to cache the guarded strided variant.
     * @return An independently retained copy safe across evictions.
     * @throws std::runtime_error For compilation failure. No failure is cached.
     */
    template <typename Factory>
    [[nodiscard]] Program
    Get(const Kernel& kernel, Factory&& compile, bool views = false, bool tail = false) {
        /*
         * Compare the complete executable graph instead of an address or hash.
         * Names are diagnostic only. Binding slots and literal bits live in nodes.
         */
        std::lock_guard lock(mutex_);
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            const auto& saved = it->kernel_;
            if (tail == it->tail_ && views == it->views_ && saved.Math() == kernel.Math() &&
                saved.HasCollectives() == kernel.HasCollectives() &&
                saved.BlockSize() == kernel.BlockSize() &&
                saved.GroupWords() == kernel.GroupWords() &&
                saved.ScratchWords() == kernel.ScratchWords() &&
                saved.Parameters().size() == kernel.Parameters().size() &&
                std::ranges::equal(saved.AtomicLengths(), kernel.AtomicLengths()) &&
                std::ranges::equal(saved.Nodes(), kernel.Nodes())) {
                entries_.splice(entries_.begin(), entries_, it);
                return entries_.front().program_;
            }
        }

        /*
         * Publish only successful compilations. Evict the coldest graph last.
         */
        entries_.push_front(Entry{kernel, views, tail, compile()});
        if (entries_.size() > capacity_) {
            entries_.pop_back();
        }
        return entries_.front().program_;
    }

private:

    /**
     * @brief Own both the immutable key and its device program.
     */
    struct Entry {
        /**
         * @brief Logical graph independent of runtime bindings.
         */
        Kernel kernel_;

        /**
         * @brief Whether generated loads and stores apply runtime strides.
         */
        bool views_;

        /**
         * @brief Specialize guarding once for every nonempty partial group.
         */
        bool tail_;

        /**
         * @brief Device resources retained by active launches.
         */
        Program program_;
    };

    /**
     * @brief Maximum native programs retained per executor.
     */
    static constexpr std::size_t capacity_ = 8;

    /**
     * @brief Serialize misses and recency updates for shared Computer copies.
     */
    std::mutex mutex_;

    /**
     * @brief Frozen keys and native programs in most recently used order.
     */
    std::list<Entry> entries_;
};

}  // namespace XOS::Parallix::Detail

#endif
