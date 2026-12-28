/**
 * @file dispatch.h
 * @brief Share checked array bindings and scalar packing across execution paths.
 */

#ifndef PARALLIX_CORE_DISPATCH_H
#define PARALLIX_CORE_DISPATCH_H

#include "ir/kernel.h"
#include "view.h"

namespace XOS::Parallix {

/**
 * @brief Borrow disjoint arrays and parameter values for one synchronous launch.
 */
struct Dispatch {
    /**
     * @brief Number of logical threads, including zero.
     */
    std::uint32_t count_;

    /**
     * @brief Host arrays in declaration order. Inputs remain unchanged.
     */
    std::span<const std::span<float>> buffers_;

    /**
     * @brief Scalar values in declaration order. Must not alias writable storage.
     */
    std::span<const float> parameters_{};

    /**
     * @brief Row-major extents, one through four axes. Empty selects a single axis of count_.
     */
    std::span<const std::uint32_t> shape_{};

    /**
     * @brief Immutable tables of packed words in declaration order. Borrowed through completion.
     */
    std::span<const std::span<const std::uint32_t>> tables_{};

    /**
     * @brief Disjoint writable unsigned word spans for atomic bindings in declaration order.
     */
    std::span<const std::span<std::uint32_t>> atomics_{};

    /**
     * @brief Optional float views in place of buffers_. The caller retains storage through
     * completion.
     */
    std::span<const View> views_{};
};

/**
 * @brief Reject unlowered operations before generating code or writing memory.
 * @param kernel Frozen program.
 * @param backend Diagnostic target name.
 * @param available Allow WARP_CPU only for host execution or deferred target selection.
 * @throws std::invalid_argument For unimplemented extensions or an empty kernel.
 */
void CheckSupport(
    const Kernel&    kernel,
    std::string_view backend,
    MathMode         available = MathMode::PORTABLE);

/**
 * @brief Validate a binding set before device submission.
 * @param kernel Frozen declaration order.
 * @param dispatch Borrowed invocation arguments.
 * @throws std::invalid_argument For inconsistent extents, counts or overlapping storage.
 */
void Validate(const Kernel& kernel, const Dispatch& dispatch);

namespace Detail {

/**
 * @brief Check active memory extents and aliasing across all bindings in a launch or task graph.
 * @param buffers Ordered float array labels.
 * @param lengths Required atomic extents.
 * @param dispatch Borrowed host views.
 * @param nativeSlot Internally validated device allocation, absent by default.
 * @throws std::invalid_argument For inconsistent extents or overlapping ranges.
 */
void ValidateStorage(
    std::span<const std::string>   buffers,
    std::span<const std::uint32_t> lengths,
    const Dispatch&                dispatch,
    std::size_t                    nativeSlot = SIZE_MAX);

}  // namespace Detail

/**
 * @brief Encode the shared scalar binding used by device programs.
 * @param dispatch Borrowed invocation.
 * @return Count, four extents, parameter bits, table descriptors and contents.
 */
[[nodiscard]] std::vector<std::uint32_t> PackArguments(const Dispatch& dispatch);

/**
 * @brief Default tile width for collective operations and width-independent programs.
 */
inline constexpr std::uint32_t kGroupSize = 64;

namespace Detail {
/**
 * @brief Determine the number of independent CPU invocations.
 * @param kernel Logical program before CPU group lowering.
 * @param count Logical domain size before padding.
 * @return Individual lane count or number of complete and partial workgroups.
 */
[[nodiscard]] inline std::uint32_t HostWorkItems(
    const Kernel& kernel,
    std::uint32_t count) noexcept {
    return kernel.HasCollectives() ? kernel.BlockCount(count) : count;
}
}  // namespace Detail

}  // namespace XOS::Parallix

#endif
