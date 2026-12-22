/**
 * @file batch.h
 * @brief Reusable batches of separately allocated, independently traceable objects.
 */

#ifndef COMPONENTS_MEMORA_BATCH_H
#define COMPONENTS_MEMORA_BATCH_H

#include "local.h"
#include "root-range.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <utility>

namespace XOS::Memora {

/**
 * @brief A fixed-capacity local root buffer. Destroy it before the owning thread.
 * Clear releases all batch roots at once. A separate Local or Field can retain any element.
 */
template <typename T>
class Batch final {
public:

    /**
     * @brief Registers one contiguous root range on its owner. Allocation failure leaves zero
     * capacity.
     * @param thread Active attachment outliving this buffer.
     * @param capacity Maximum number of simultaneous values.
     */
    Batch(Thread& thread, std::size_t capacity) noexcept : thread_(thread) {
        thread_.Poll();
        if (capacity &&
            capacity <= (std::numeric_limits<std::ptrdiff_t>::max)() / sizeof(Detail::Cell*)) {
            storage_.reset(new (std::nothrow) Detail::Cell*[capacity]);
            if (storage_) {
                capacity_ = capacity;
            }
        }

        /*
         * Publish only the prefix constructed by Emplace. Spare slots need no initialization.
         */
        range_.cells_ = storage_.get();
        range_.runs_  = runs_.data();

        /*
         * Reserve at most one descriptor per expected full span plus two boundaries.
         * Large object types and badly fragmented batches retain the scalar fallback.
         */
        const auto slots = Detail::Span::Capacity(Local<T>::layout_);
        const auto count = capacity_ / slots + 2;
        if (slots >= 64 && count > runs_.size()) {
            extra_runs_.reset(new (std::nothrow) Detail::RootRun[count]);
            if (extra_runs_) {
                run_limit_   = count;
                range_.runs_ = extra_runs_.get();
            }
        }
        range_.previous_        = &thread_.ranges_;
        range_.next_            = thread_.ranges_.next_;
        range_.next_->previous_ = &range_;
        thread_.ranges_.next_   = &range_;
    }

    /**
     * @brief Removes the entire range before the backing array is destroyed.
     */
    ~Batch() {
        thread_.CheckActive();
        range_.previous_->next_ = range_.next_;
        range_.next_->previous_ = range_.previous_;
    }

    /**
     * @brief Preserves the stable root range address.
     * @param other Existing batch.
     */
    Batch(const Batch& other) = delete;

    /**
     * @brief Prevents aliasing the backing array.
     * @param other Existing batch.
     * @return Unavailable.
     */
    Batch& operator=(const Batch& other) = delete;

    /**
     * @brief Appends a new independent object without allocating a Local for it.
     * @param args Forwarded constructor arguments.
     * @return False if full or out of storage, with all existing entries preserved.
     * @throws Propagates constructor errors without extending the visible prefix.
     */
    template <typename... Args>
    [[nodiscard]] bool Emplace(Args&&... args) {
        thread_.Poll();
        if (range_.size_ == capacity_) [[unlikely]] {
            return false;
        }

        /*
         * A refill may park, so extend the scanned prefix only after allocation succeeds.
         */
        range_.saved_runs_ = 0;
        auto* cell         = Local<T>::Allocate(thread_, std::forward<Args>(args)...);
        if (!cell) [[unlikely]] {
            return false;
        }
        RecordRun(cell->span_, cell->span_->cursor_ - 1, 1);
        range_.cells_[range_.size_++] = cell;
        return true;
    }

    /**
     * @brief Fills remaining slots in bounded runs. The generator cannot block or call managed
     * code.
     * @param generate Nonthrowing function from the absolute batch index to a value of T.
     * @return True when full. On allocation failure Size reports the committed prefix.
     * @details Example: batch.Generate([](std::size_t i) noexcept { return Value(i); });
     */
    template <typename F>
        requires(
            std::is_nothrow_invocable_v<F&, std::size_t> &&
            std::is_same_v<std::invoke_result_t<F&, std::size_t>, T> &&
            std::is_nothrow_move_constructible_v<T> && std::is_trivially_destructible_v<T> &&
            !std::is_pointer_v<T>)
    [[nodiscard]] bool Generate(F&& generate) noexcept {
        thread_.CheckActive();
        if (!capacity_) {
            return false;
        }

        /*
         * Bound the time between safepoints even on an entirely empty page.
         */
        if constexpr (
            !Local<T>::layout_.scan_ && std::is_trivially_copyable_v<T> && !std::is_const_v<T> &&
            !std::is_volatile_v<T>) {
            if (range_.saved_runs_) {
                Rebuild(generate);
                return true;
            }
        }

        /*
         * Limit fresh allocation transactions to the same poll interval as reuse.
         */
        constexpr std::size_t kRun = 128;
        while (range_.size_ < capacity_) {
            thread_.Poll();

            /*
             * A prior run is fully visible to the collector if refill needs to park.
             */
            auto* page = Local<T>::AcquirePage(thread_);
            if (!page) {
                return false;
            }

            /*
             * Keep both cursors in registers while the constructor cannot reenter.
             */
            const auto start  = range_.size_;
            const auto first  = page->cursor_;
            const auto count  = (std::min)({kRun, capacity_ - start, page->end_ - first});
            auto*      output = range_.cells_ + start;
            auto*      bytes  = page->storage_ + first * sizeof(Detail::Box<T>);
            thread_.state_    = Thread::State::BUSY;
            for (std::size_t i = 0; i < count; ++i) {
                /*
                 * Each element has its own cell identity and can outlive its batch.
                 */
                auto* box = ::new (bytes + i * sizeof(Detail::Box<T>))
                    Detail::Box<T>(page, std::invoke(generate, start + i));
#if MEMORA_EXPLICIT_INDEX
                box->index_ = first + i;
#endif
                output[i] = box;
            }
            RecordRun(page, first, count);
            page->cursor_ += count;
            page->used_ += count;
            range_.size_ += count;
            thread_.state_ = Thread::State::ACTIVE;
        }
        return true;
    }

    /**
     * @brief Visits the initialized prefix in order. The callback cannot reenter or block.
     * @param visit Nonthrowing function accepting the absolute index and a borrowed const value.
     */
    template <typename F>
        requires std::is_nothrow_invocable_v<F&, std::size_t, const T&>
    void ForEach(F&& visit) const noexcept {
        /*
         * Keep safepoints bounded while amortizing ownership and bounds checks.
         */
        thread_.CheckActive();
        constexpr std::size_t kLimit = 128;
        for (std::size_t start = 0; start < range_.size_;) {
            thread_.Poll();

            /*
             * A callback may inspect the value but cannot invalidate the active range.
             */
            const auto end = (std::min)(start + kLimit, range_.size_);
            thread_.state_ = Thread::State::BUSY;
            for (; start < end; ++start) {
                /*
                 * The range remains protected for this whole transaction.
                 */
                const auto* box = static_cast<const Detail::Box<T>*>(range_.cells_[start]);
                std::invoke(visit, std::size_t(start), box->value_);
            }
            thread_.state_ = Thread::State::ACTIVE;
        }
    }

    /**
     * @brief Borrows one value until Clear or destruction. Never transfer this reference.
     * @param index Position below Size().
     * @return Managed value protected by the batch.
     */
    [[nodiscard]] T& operator[](std::size_t index) const noexcept {
        return static_cast<Detail::Box<T>*>(At(index))->value_;
    }

    /**
     * @brief Protects an individual item across Clear or batch destruction.
     * @param index Position below Size().
     * @return Independent local root.
     */
    [[nodiscard]] Local<T> Get(std::size_t index) const noexcept {
        /*
         * The returned local can create a persistent, weak or field reference.
         */
        auto* cell = At(index);
        exported_  = true;
        return Local<T>(thread_, cell);
    }

    /**
     * @brief Releases all batch roots in constant time. Independent references remain valid.
     */
    void Clear() noexcept {
        thread_.CheckActive();

        /*
         * Only Generate can reuse complete leaf runs with no independent handle ever
         * handed out. The collector may discard this hint on the next poll.
         */
        range_.saved_runs_ = !exported_ && range_.covered_ == capacity_ ? range_.run_count_ : 0;
        exported_          = false;
        range_.size_       = 0;
        range_.covered_    = 0;
        range_.run_count_  = 0;
    }

    /**
     * @brief Reports the initialized prefix length.
     * @return Live batch root count.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        thread_.CheckActive();
        return range_.size_;
    }

    /**
     * @brief Reports reserved root slots.
     * @return Maximum size or zero on storage failure.
     */
    [[nodiscard]] std::size_t Capacity() const noexcept {
        return capacity_;
    }

private:

    /**
     * @brief Borrowed thread and local root storage outside the managed heap.
     */
    Thread&                          thread_;
    std::unique_ptr<Detail::Cell*[]> storage_;
    std::size_t                      capacity_ = 0;
    Detail::RootRange                range_;

    /**
     * @brief Keep the first few contiguous spans inline. Fragmentation never forces another
     * allocation.
     */
    std::array<Detail::RootRun, 8> runs_;

    /**
     * @brief Optional larger interval table for batches spanning many ordinary pages.
     */
    std::unique_ptr<Detail::RootRun[]> extra_runs_;
    std::size_t                        run_limit_ = runs_.size();

    /**
     * @brief Any call to Get disables in-place reuse for the entire current generation.
     */
    mutable bool exported_ = false;

    /**
     * @brief Restarts exclusively borrowed leaf lifetimes in a previously filled range.
     * @param generate Nonthrowing generator following the Generate contract.
     */
    template <typename F>
    void Rebuild(F& generate) noexcept {
        /*
         * No safepoint between testing saved_runs_ and restoring protection.
         * Every cell still contains an initialized leaf and the same stable header.
         */
        range_.run_count_ = std::exchange(range_.saved_runs_, 0);
        range_.covered_   = capacity_;
        range_.size_      = capacity_;

        /*
         * Bound each transaction so a collector can scan the full range between runs.
         */
        constexpr std::size_t kLimit = 128;
        std::size_t           index  = 0;
        for (std::size_t r = 0; r < range_.run_count_; ++r) {
            /*
             * Use slot addresses directly to avoid reading the pointer array again.
             */
            const auto& run     = range_.runs_[r];
            auto*       storage = run.page_->storage_;
            for (auto begin = run.first_; begin < run.end_;) {
                thread_.Poll();

                /*
                 * The collector never reads a leaf payload. Preserve its cell prefix.
                 */
                const auto stop = (std::min)(run.end_, begin + kLimit);
                thread_.state_  = Thread::State::BUSY;
                while (begin < stop) {
                    /*
                     * Restart just the trivial payload lifetime at its original address.
                     */
                    auto* box = std::launder(reinterpret_cast<Detail::Box<T>*>(
                        storage + begin * sizeof(Detail::Box<T>)));
                    std::construct_at(
                        std::addressof(box->value_), std::invoke(generate, std::size_t(index)));
                    ++index;
                    ++begin;
                }
                thread_.state_ = Thread::State::ACTIVE;
            }
        }
        thread_.recycled_ += capacity_;
    }

    /**
     * @brief Coalesces only allocator-proven adjacent slots into the precise prefix.
     * @param page Page leased to this thread.
     * @param first First committed slot.
     * @param count Number of consecutive constructed cells.
     */
    void RecordRun(Detail::Span* page, std::size_t first, std::size_t count) noexcept {
        /*
         * Overflow of the run array ends the compressed prefix until Clear.
         */
        if (range_.covered_ != range_.size_) {
            return;
        }
        if (range_.run_count_) {
            /*
             * Multiple bounded construction chunks may belong to the same run.
             */
            auto& last = range_.runs_[range_.run_count_ - 1];
            if (last.page_ == page && last.end_ == first) {
                last.end_ += count;
                range_.covered_ += count;
                return;
            }
        }
        if (range_.run_count_ < run_limit_) {
            range_.runs_[range_.run_count_++] = {page, first, first + count};
            range_.covered_ += count;
        }
    }

    /**
     * @brief Checks ownership and bounds before borrowing a cell.
     * @param index Position below Size().
     * @return Non-null cell in the initialized prefix.
     */
    Detail::Cell* At(std::size_t index) const noexcept {
        thread_.Poll();
        if (index >= range_.size_) [[unlikely]] {
            std::abort();
        }
        return range_.cells_[index];
    }
};

}

#endif
