/**
 * @file fill-workers.cc
 * @brief Bounded synchronous CPU fill workers that park between drawing bursts.
 */

#include "fill-workers.h"
#include "composite-opt.h"

#if defined(XOS_PICASSO_CAN_NEON)
#include <algorithm>
#include <array>
#include <atomic>
#include <pthread.h>
#include <pthread/qos.h>
#include <unistd.h>

namespace XOS::Picasso::Detail {
namespace {

class Workers;

/**
 * @brief Keeps one worker's hand-off state on a separate Apple silicon cache line.
 */
struct alignas(128) Slot {
    /**
     * @brief Owning pool, stable through thread termination.
     */
    Workers* owner_ = nullptr;

    /**
     * @brief Band index following the caller's first band.
     */
    std::size_t index_ = 0;

    /**
     * @brief Native join handle.
     */
    pthread_t thread_{};

    /**
     * @brief Atomic publication, execution, completion and parking state.
     */
    std::atomic<unsigned> state_{0};
};

/**
 * @brief Shares one job at a time, using the caller as the first participant.
 */
class Workers {
public:

    /**
     * @brief Creates up to three helpers; thread resource shortages reduce parallelism.
     */
    Workers() noexcept {
        const auto count = std::clamp<long>(sysconf(_SC_NPROCESSORS_ONLN), 1, 4);
        for (long i = 1; i < count; ++i) {
            auto& slot  = slots_[i - 1];
            slot.owner_ = this;
            slot.index_ = i;
            if (pthread_create(&slot.thread_, nullptr, Run, &slot) != 0) {
                break;
            }
            ++count_;
        }
    }

    /**
     * @brief Wakes and joins each helper before freeing its state.
     */
    ~Workers() {
        for (std::size_t i = 0; i + 1 < count_; ++i) {
            slots_[i].state_.store(kStop, std::memory_order_release);
            slots_[i].state_.notify_one();
        }
        for (std::size_t i = 0; i + 1 < count_; ++i) {
            pthread_join(slots_[i].thread_, nullptr);
        }
    }

    /**
     * @brief Publishes a borrowed operation, performs the first band, and waits for its peers.
     * @param rows Number of independently writable rows.
     * @param context Borrowed operation state.
     * @param write Executes the requested interval.
     * @return False if another canvas already owns the workers or parallelism is unavailable.
     */
    bool Try(
        std::size_t rows,
        void*       context,
        void (*write)(void*, std::size_t, std::size_t) noexcept) noexcept {
        if (count_ < 2 || rows < count_ || busy_.test_and_set(std::memory_order_acquire)) {
            return false;
        }
        rows_    = rows;
        context_ = context;
        write_   = write;
        for (std::size_t i = 0; i + 1 < count_; ++i) {
            if (slots_[i].state_.exchange(kWork, std::memory_order_acq_rel) == kParked) {
                slots_[i].state_.notify_one();
            }
        }
        Write(0);
        /*
         * If a helper is asleep or descheduled, take its unclaimed band on the caller.
         * Only a helper that has already started writing can hold up synchronous return.
         */
        for (std::size_t i = 0; i + 1 < count_; ++i) {
            unsigned expected = kWork;
            if (slots_[i].state_.compare_exchange_strong(
                    expected, kIdle, std::memory_order_acq_rel)) {
                Write(i + 1);
            }
        }
        for (std::size_t i = 0; i + 1 < count_; ++i) {
            while (slots_[i].state_.load(std::memory_order_acquire) == kRunning) {
                __asm__ volatile("yield");
            }
        }
        busy_.clear(std::memory_order_release);
        return true;
    }

private:

    /**
     * @brief Runs one worker, briefly spinning between consecutive foreground draws.
     * @param raw Stable slot passed to pthread_create.
     * @return Null at pool destruction.
     */
    static void* Run(void* raw) noexcept {
        auto& slot = *static_cast<Slot*>(raw);
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
        while (true) {
            auto state = slot.state_.load(std::memory_order_acquire);
            for (unsigned i = 0; state == kIdle && i < 2048; ++i) {
                __asm__ volatile("yield");
                state = slot.state_.load(std::memory_order_acquire);
            }
            if (state == kStop) {
                return nullptr;
            }
            if (state == kWork &&
                slot.state_.compare_exchange_strong(state, kRunning, std::memory_order_acq_rel)) {
                slot.owner_->Write(slot.index_);
                slot.state_.store(kIdle, std::memory_order_release);
            } else if (state == kIdle && slot.state_.compare_exchange_strong(state, kParked)) {
                slot.state_.wait(kParked, std::memory_order_acquire);
            }
        }
    }

    /**
     * @brief Divides rows into disjoint bands without overflowing the input row count.
     * @param index Participant index, including zero for the caller.
     */
    void Write(std::size_t index) const noexcept {
        const auto per   = rows_ / count_;
        const auto extra = rows_ % count_;
        const auto start = per * index + std::min(index, extra);
        write_(context_, start, start + per + (index < extra));
    }

    /**
     * @brief State transitions used for release/acquire publication and parking.
     */
    enum : unsigned {
        /**
         * @brief Worker has published completion and can accept another band.
         */
        kIdle,

        /**
         * @brief Worker is parked and must be notified after publication.
         */
        kParked,

        /**
         * @brief Published band is available to the worker or the caller.
         */
        kWork,

        /**
         * @brief Shut down after the final synchronous completion.
         */
        kStop,

        /**
         * @brief Worker owns this band and the caller must wait for its stores.
         */
        kRunning
    };

    /**
     * @brief Worker records with independent notification words.
     */
    std::array<Slot, 3> slots_{};

    /**
     * @brief Number of successfully started participants including the caller.
     */
    std::size_t count_ = 1;

    /**
     * @brief Exclusive publication token shared by concurrent renderers.
     */
    std::atomic_flag busy_{};

    /**
     * @brief Number of rows in the currently published operation.
     */
    std::size_t rows_ = 0;

    /**
     * @brief Operation state valid through the last completion barrier.
     */
    void* context_ = nullptr;

    /**
     * @brief Synchronous row writer for the current operation.
     */
    void (*write_)(void*, std::size_t, std::size_t) noexcept = nullptr;
};

}

/**
 * @brief Lazily starts the process-wide helpers at the first eligible draw.
 * @param rows Available bands.
 * @param context Operation state.
 * @param write Row kernel.
 * @return Whether the work completed on the shared pool.
 */
bool TryParallelFill(
    std::size_t rows,
    void*       context,
    void (*write)(void*, std::size_t, std::size_t) noexcept) noexcept {
    static Workers workers;
    return workers.Try(rows, context, write);
}

}
#endif
