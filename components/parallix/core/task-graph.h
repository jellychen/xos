/**
 * @file task-graph.h
 * @brief Record and replay ordered kernel launches with named, rebindable resources.
 */

#ifndef PARALLIX_CORE_TASK_GRAPH_H
#define PARALLIX_CORE_TASK_GRAPH_H

#include "dispatch.h"

#include <initializer_list>
#include <optional>
#include <vector>

namespace XOS::Parallix {

class Computer;

/**
 * @brief Own an ordered sequence of kernels sharing a launch domain. Repeated binding names share
 * storage. Replay through Computer::Run with fresh data each time.
 */
class TaskGraph final {
public:

    /**
     * @brief Freeze kernels and resolve their binding names in order of first use.
     * @param kernels Nonempty ordered programs copied during construction.
     * @throws std::invalid_argument For unsupported operations or incompatible bindings.
     */
    explicit TaskGraph(std::span<const Kernel> kernels);

    /**
     * @brief Freeze kernels and resolve their binding names in order of first use.
     * @param kernels Nonempty ordered programs copied during construction.
     * @throws std::invalid_argument For unsupported operations or incompatible bindings.
     */
    TaskGraph(std::initializer_list<Kernel> kernels);

    /**
     * @brief Set ordered iterations, rebuilding the per-lane loop only when the count changes.
     * @param count Number of iterations. Zero validates without executing.
     * @throws std::bad_alloc On allocation failure during recording.
     */
    void Repeat(std::uint32_t count);

    /**
     * @brief Count planned kernel dispatches for one nonempty replay, excluding queue overhead.
     * @return Zero for validation only and one for a fully fused per-lane graph.
     */
    [[nodiscard]] std::uint64_t DispatchCount() const noexcept {
        return fused_ ? 1 : static_cast<std::uint64_t>(repeats_) * steps_.size();
    }

    /**
     * @brief Omit the final GPU readback of a temporary float or atomic array.
     * @param name Existing binding. Its initial values still matter for partial writes.
     * @throws std::invalid_argument For an unknown or immutable table binding.
     * @details The bound host range has unspecified contents after execution on any backend.
     */
    void Scratch(std::string_view name);

    /**
     * @brief Inspect the float arrays required by a replay.
     * @return Names in binding order, valid for the graph lifetime.
     */
    [[nodiscard]] std::span<const std::string> Buffers() const noexcept {
        return buffers_;
    }

    /**
     * @brief Inspect the scalar parameters required by a replay.
     * @return Names in binding order, valid for the graph lifetime.
     */
    [[nodiscard]] std::span<const std::string> Parameters() const noexcept {
        return parameters_;
    }

    /**
     * @brief Inspect the read-only tables required by a replay.
     * @return Names in binding order, valid for the graph lifetime.
     */
    [[nodiscard]] std::span<const std::string> Tables() const noexcept {
        return tables_;
    }

    /**
     * @brief Inspect the atomic arrays required by a replay.
     * @return Names in binding order, valid for the graph lifetime.
     */
    [[nodiscard]] std::span<const std::string> Atomics() const noexcept {
        return atomics_;
    }

private:

    friend class Computer;

    /**
     * @brief Own one program and its local to global binding maps.
     */
    struct Step {
        /**
         * @brief Frozen instructions for this task.
         */
        Kernel kernel_;

        /**
         * @brief Global indices of this task's float arrays.
         */
        std::vector<std::size_t> buffers_;

        /**
         * @brief Global indices of this task's scalar parameters.
         */
        std::vector<std::size_t> parameters_;

        /**
         * @brief Global indices of this task's read-only tables.
         */
        std::vector<std::size_t> tables_;

        /**
         * @brief Global indices of this task's atomic arrays.
         */
        std::vector<std::size_t> atomics_;
    };

    /**
     * @brief Validate all mapped arguments before submitting the first task.
     * @param computer Selected execution context.
     * @param dispatch Shared logical domain and bindings in first-use order, borrowed for this
     * call.
     * @throws std::invalid_argument For inconsistent bindings or invalid launch dimensions.
     * @throws std::runtime_error On device failure. Partial results are unspecified.
     */
    void Replay(const Computer& computer, const Dispatch& dispatch) const;

    /**
     * @brief Fuse only straight-line kernels whose array accesses all address the current lane.
     * @param count Iterations to record without barriers between independent lanes.
     * @return A single program preserving binding order, or no program when a boundary is needed.
     * @throws std::bad_alloc On allocation failure during recording.
     */
    [[nodiscard]] std::optional<Kernel> Fuse(std::uint32_t count) const;

    /**
     * @brief Optional single dispatch. Keep original tasks for validation and changing repeats.
     */
    std::optional<Kernel> fused_;

    /**
     * @brief Ordered tasks with an implicit completion barrier between each pair.
     */
    std::vector<Step> steps_;

    /**
     * @brief Iterations sharing the same bindings and device allocations.
     */
    std::uint32_t repeats_ = 1;

    /**
     * @brief Names of temporary bindings whose final values are never required by the host.
     */
    std::vector<std::string> scratch_;

    /**
     * @brief First-use labels for float arrays.
     */
    std::vector<std::string> buffers_;

    /**
     * @brief First-use labels for scalar parameters.
     */
    std::vector<std::string> parameters_;

    /**
     * @brief First-use labels for read-only tables.
     */
    std::vector<std::string> tables_;

    /**
     * @brief First-use labels for atomic arrays.
     */
    std::vector<std::string> atomics_;

    /**
     * @brief Required element counts for globally shared atomic arrays.
     */
    std::vector<std::uint32_t> lengths_;
};

}  // namespace XOS::Parallix

#endif
