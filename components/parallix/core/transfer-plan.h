/**
 * @file transfer-plan.h
 * @brief Deduplicate device allocations and identify host transfers for a submission.
 */

#ifndef PARALLIX_CORE_TRANSFER_PLAN_H
#define PARALLIX_CORE_TRANSFER_PLAN_H

#include "invocation.h"
#include "storage.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Map a local shader slot to an allocation with the access mode of this use.
 */
struct Slot {
    /**
     * @brief Shared allocation index.
     */
    std::size_t index_;

    /**
     * @brief Whether this particular shader expects writable storage.
     */
    bool writable_;
};

/**
 * @brief Own packed metadata and reference shared host arrays until queue completion.
 */
class TransferPlan final {
public:

    /**
     * @brief Assign a single allocation per active range in a checked batch.
     * @param batch Borrowed invocations sharing a validated graph domain.
     * @param limit Maximum byte size per binding.
     * @throws std::length_error When a binding is too large.
     */
    TransferPlan(std::span<const Invocation> batch, std::uint64_t limit);

    /**
     * @brief Unique ranges with upload and readback requirements.
     */
    std::vector<Storage> storage_;

    /**
     * @brief Local shader arguments per launch, including the trailing metadata slot.
     */
    std::vector<std::vector<Slot>> bindings_;

private:

    /**
     * @brief Stable backing memory for argument blocks.
     */
    std::vector<std::vector<std::uint32_t>> words_;
};

/**
 * @brief Validate the entire batch before any device side effects.
 * @param batch Ordered programs with either all empty or all nonempty domains.
 * @param backend Diagnostic name.
 * @param available Allow WARP_CPU only for host execution or deferred target selection.
 * @return True when the domain has at least one lane.
 * @throws std::invalid_argument On invalid bindings or unsupported operations.
 */
[[nodiscard]] bool HasWork(
    std::span<const Invocation> batch,
    std::string_view            backend,
    MathMode                    available = MathMode::PORTABLE);

}  // namespace XOS::Parallix::Detail

#endif
