/**
 * @file driver.h
 * @brief Share the same discovery and initialization contract across all backends.
 */

#ifndef PARALLIX_CORE_DRIVER_H
#define PARALLIX_CORE_DRIVER_H

#include "computer.h"
#include "invocation.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Retain one native execution context for host calls and resident submissions.
 */
using Submit = std::function<void(std::span<const Invocation>, std::uint32_t)>;

/**
 * @brief Register a discovery callback and factory as a single immutable unit.
 */
struct Driver {
    /**
     * @brief Discover backend-local names in ordinal order.
     */
    std::vector<std::string> (*names_)();

    /**
     * @brief Initialize an adapter or fail before any kernel can be submitted.
     */
    Submit (*create_)(std::uint32_t);

    /**
     * @brief Optional factory installing a native allocator on the same execution device.
     */
    Submit (*open_)(std::uint32_t, ResidentContext&) = nullptr;

    /**
     * @brief Open one execution device and register any available array operations.
     * @param ordinal Adapter index.
     * @param context Queue state belonging to the new computer.
     * @return Executor sharing the selected native device with any registered allocator.
     * @throws std::runtime_error For initialization failures.
     */
    [[nodiscard]] Submit Open(std::uint32_t ordinal, ResidentContext& context) const {
        return open_ ? open_(ordinal, context) : create_(ordinal);
    }
};

/**
 * @brief Look up a compiled execution backend without initializing other APIs.
 * @param backend Requested API.
 * @return Static factory pair.
 * @throws std::invalid_argument For unavailable or source-only backends.
 */
[[nodiscard]] const Driver& FindDriver(Backend backend);

}  // namespace XOS::Parallix::Detail

#endif
