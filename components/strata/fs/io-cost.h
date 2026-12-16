/**
 * @file io-cost.h
 * @brief Exclusive foreground timings for the optional I/O attribution benchmark.
 */

#ifndef STRATA_FS_IO_COST_H
#define STRATA_FS_IO_COST_H

#ifdef STRATA_IO_COSTS
#include <array>
#include <chrono>
#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief Disjoint stages of a checked operation, ordered as in the benchmark output.
 */
enum class IoStage : unsigned {
    /**
     * @brief Path, file revision and live namespace bookkeeping outside the database.
     */
    NAME,

    /**
     * @brief Resolve or update file page maps and outer workspace extents.
     */
    MAP,

    /**
     * @brief Read a metadata record, including cursor positioning in cached trees.
     */
    GET,

    /**
     * @brief Insert, replace or erase an index record.
     */
    SET,

    /**
     * @brief Transfer physical metadata, including address translation.
     */
    INDEX,

    /**
     * @brief Prepare, publish or seal a transaction outside its nested I/O and sync.
     */
    COMMIT,

    /**
     * @brief Content stream transfer, including host calls and workspace routing.
     */
    DATA,

    /**
     * @brief Encode a compressed page.
     */
    PACK,

    /**
     * @brief Decode a compressed page.
     */
    UNPACK,

    /**
     * @brief Compute a content fingerprint or verify a partial slice.
     */
    HASH,

    /**
     * @brief Search or reconstruct shared fragments outside nested operations.
     */
    SPANS,

    /**
     * @brief Page materialization, allocation and patch processing outside nested operations.
     */
    PAGE,

    /**
     * @brief Force the native volume descriptor to durable storage.
     */
    SYNC,

    /**
     * @brief Compare the returned buffer with the independent benchmark model.
     */
    VERIFY,

    /**
     * @brief Number of reported stages.
     */
    COUNT
};

/**
 * @brief Caller-owned counters for one foreground phase on a single thread.
 */
struct IoCosts {
    /**
     * @brief Exclusive elapsed nanoseconds and scope calls by stage.
     */
    std::array<std::uint64_t, static_cast<unsigned>(IoStage::COUNT)> ns_{}, calls_{};

    /**
     * @brief Borrowed until the benchmark ends the current measurement interval.
     */
    inline static thread_local IoCosts* current_ = nullptr;
};

/**
 * @brief Charge nested work only once, including early returns and recursive lookups.
 */
class IoScope {
public:

    /**
     * @brief Start one scoped interval only while the calling thread is being measured.
     * @param stage Operation enclosing any more specific nested intervals.
     */
    explicit IoScope(IoStage stage) noexcept : costs_(IoCosts::current_), stage_(stage) {
        if (costs_) {
            parent_ = active_;
            active_ = this;
            start_  = Clock::now();
        }
    }

    /**
     * @brief An active timing interval belongs to its original stack frame.
     * @param other Scope that cannot be copied.
     */
    IoScope(const IoScope& other) = delete;

    /**
     * @brief Assignment cannot transfer a live measurement.
     * @param other Scope that cannot be assigned.
     * @return Assignment is disabled.
     */
    IoScope& operator=(const IoScope& other) = delete;

    /**
     * @brief Subtract directly nested intervals and restore the enclosing stage.
     */
    ~IoScope() {
        if (costs_) {
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start_).count();
            const auto index = static_cast<unsigned>(stage_);
            costs_->ns_[index] += elapsed - nested_;
            ++costs_->calls_[index];
            if (parent_) {
                parent_->nested_ += elapsed;
            }
            active_ = parent_;
        }
    }

    /**
     * @brief Preserve an index transfer when a child stream becomes outer container data.
     * @param metadata True when the local caller is accessing the index.
     * @return Logical stream being accessed across both layers.
     */
    static IoStage Stream(bool metadata) noexcept {
        return metadata || (active_ && active_->stage_ == IoStage::INDEX) ? IoStage::INDEX
                                                                          : IoStage::DATA;
    }

private:

    /**
     * @brief Active stack and borrowed parent on the current benchmark thread.
     */
    inline static thread_local IoScope* active_ = nullptr;
    IoScope*                            parent_ = nullptr;

    /**
     * @brief Enclosing interval, stage and the sum of all direct child durations.
     */
    using Clock = std::chrono::steady_clock;
    IoCosts*          costs_;
    IoStage           stage_;
    Clock::time_point start_{};
    std::uint64_t     nested_ = 0;
};

}

#define STRATA_IO_STAGE(name) \
    ::XOS::Strata::Detail::IoScope ioScope(::XOS::Strata::Detail::IoStage::name)
#else
#define STRATA_IO_STAGE(name) ((void)0)
#endif

#endif
