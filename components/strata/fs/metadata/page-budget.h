/**
 * @file page-budget.h
 * @brief Bound decoded B+ tree slabs across every pager of a physical volume.
 */

#ifndef STRATA_FS_METADATA_PAGE_BUDGET_H
#define STRATA_FS_METADATA_PAGE_BUDGET_H

#include <atomic>
#include <cstdint>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Charge only actual slab growth, never the common page lookup path.
 */
class PageBudget {
public:

    /**
     * @brief Configure the byte ceiling before opening the directory.
     * @param bytes Nonnegative limit shared by the directory and workspace pagers.
     */
    void SetLimit(std::int64_t bytes) noexcept {
        limit_.store(bytes, std::memory_order_relaxed);
    }

    /**
     * @brief Reserve the next slab without exceeding the aggregate allowance.
     * @param bytes Positive slab size.
     * @return True when the caller may allocate.
     */
    bool Claim(std::int64_t bytes) noexcept {
        const auto limit = limit_.load(std::memory_order_relaxed);
        auto       used  = Reserved();
        while (bytes <= limit - used) {
            if (reserved_.compare_exchange_weak(used, used + bytes, std::memory_order_relaxed)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Release completed or failed allocations.
     * @param bytes Previously reserved slab bytes.
     */
    void Release(std::int64_t bytes) noexcept {
        reserved_.fetch_sub(bytes, std::memory_order_relaxed);
    }

    /**
     * @brief Inspect aggregate usage independently of the engine locks.
     * @return Allocated and in-flight bytes.
     */
    std::int64_t Reserved() const noexcept {
        return reserved_.load(std::memory_order_relaxed);
    }

private:

    /**
     * @brief Neither counter publishes pager contents.
     */
    std::atomic<std::int64_t> limit_{0}, reserved_{0};
};

}

#endif
