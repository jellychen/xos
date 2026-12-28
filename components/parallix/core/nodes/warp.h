/**
 * @file warp.h
 * @brief Separate Warp name coverage from executable overloads.
 */

#ifndef PARALLIX_CORE_NODES_WARP_H
#define PARALLIX_CORE_NODES_WARP_H

#include "../ir/value.h"

#include <span>
#include <string_view>
#include <vector>

namespace XOS::Parallix::Warp {

/**
 * @brief Map a documented kernel name to its domain and optional portable expansion.
 */
struct Builtin {
    /**
     * @brief Unqualified kernel name, without the Python module prefix.
     */
    std::string_view name_;

    /**
     * @brief Warp language reference category.
     */
    std::string_view group_;

    /**
     * @brief Flattened input slots in the primary overload, including vector components.
     */
    std::size_t arity_ = 0;

    /**
     * @brief Optional single-result expansion including opaque query handles.
     */
    Value (*expand_)(std::span<const Value>) = nullptr;

    /**
     * @brief Optional second operand count accepted by the expansion. Zero disables it.
     */
    std::size_t alternate_arity_ = 0;

    /**
     * @brief Optional expansion for aggregate results or operations without a return value.
     */
    std::vector<Value> (*components_)(std::span<const Value>) = nullptr;

    /**
     * @brief Required source diagnostic for a documented but removed operation.
     */
    std::string_view removed_{};

    /**
     * @brief Inclusive upper arity for regular ranges. Zero uses discrete counts.
     */
    std::size_t maximum_arity_ = 0;

    /**
     * @brief Distance between allowed counts, e.g. one coordinate and one period per axis.
     */
    std::size_t arity_step_ = 1;

    /**
     * @brief Check the number of flattened operands before invoking the adapter.
     * @param count Number of input values.
     * @return Whether an overload can accept this count.
     */
    [[nodiscard]] bool Accepts(std::size_t count) const noexcept;
};

/**
 * @brief Inspect the Warp 1.20.1 kernel inventory without creating nodes.
 * @return Static descriptors, including documented aliases.
 */
[[nodiscard]] std::span<const Builtin> Builtins() noexcept;

/**
 * @brief Look up a kernel name independently of execution support.
 * @param name Unqualified Warp name.
 * @return Static descriptor or null for an unknown name.
 */
[[nodiscard]] const Builtin* Find(std::string_view name) noexcept;

/**
 * @brief Expand one supported single-result overload into portable nodes.
 * @param name Unqualified Warp name.
 * @param args Ordered arguments. The typed graph validates operand kinds.
 * @return A scalar, shaped vector, matrix or opaque cursor scoped to the active recording.
 * @throws std::logic_error For an unknown, unsupported or mismatched overload.
 */
[[nodiscard]] Value Apply(std::string_view name, std::span<const Value> args);

/**
 * @brief Expand a supported function once, preserving state updates.
 * @param name Unqualified Warp function name.
 * @param args Ordered operands from the current recording.
 * @return Row-major components for shaped results, a single scalar or an empty list for void.
 * @throws std::logic_error For an unknown, unsupported or mismatched overload.
 */
[[nodiscard]] std::vector<Value> ApplyComponents(
    std::string_view       name,
    std::span<const Value> args);

/**
 * @brief Resolve a call with an explicit result count, including Warp tid unpacking.
 * @param name Unqualified Warp name.
 * @param args Ordered input handles. The tid overload takes no operands.
 * @param results Number of requested results, one through four for tid.
 * @return Leading logical coordinates for tid or the checked component list.
 * @throws std::logic_error For invalid operands, recording scope or result count.
 */
[[nodiscard]] std::vector<Value>
ApplyComponents(std::string_view name, std::span<const Value> args, std::size_t results);

}  // namespace XOS::Parallix::Warp

#endif
