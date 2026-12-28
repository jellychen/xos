/**
 * @file linear-access.h
 * @brief Connect immutable recording-time vectors and matrices to scalar graph operations.
 */

#ifndef PARALLIX_CORE_NODES_LINEAR_ACCESS_H
#define PARALLIX_CORE_NODES_LINEAR_ACCESS_H

#include "../ir/node.h"
#include "../ir/value.h"

#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Distinguish algebraic types that share the same flat scalar layout.
 */
enum class LinearKind {
    /**
     * @brief Ordinary vector or matrix.
     */
    PLAIN,

    /**
     * @brief Four components with Hamilton multiplication.
     */
    QUATERNION,

    /**
     * @brief Translation followed by an xyzw rotation.
     */
    TRANSFORM
};

/**
 * @brief Store a fixed vector or a rectangular matrix in the active recording.
 */
struct Linear {
    /**
     * @brief Vector length or matrix row count.
     */
    std::size_t rows_;

    /**
     * @brief Zero for vectors. A single-column matrix retains a distinct rank.
     */
    std::size_t columns_;

    /**
     * @brief Scalar node handles in row-major order, with no device allocation.
     */
    std::vector<Value> elements_;

    /**
     * @brief Recording-time overload identity, absent from device storage.
     */
    LinearKind kind_;
};

/**
 * @brief Retain shape and component storage across insertion of new recording-local handles.
 */
using LinearRef = std::shared_ptr<const Linear>;

/**
 * @brief Check a static component count before allocating or emitting an expansion.
 * @param rows Positive row count.
 * @param columns Positive column count.
 * @return Checked total number of components.
 * @throws std::invalid_argument For an empty dimension.
 * @throws std::length_error For an expansion exceeding the static component limit.
 */
[[nodiscard]] std::size_t LinearCount(std::size_t rows, std::size_t columns);

/**
 * @brief Distinguish a vector or matrix from other recording objects.
 * @param value Candidate handle.
 * @return True only for a shaped linear value of this recording.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsLinear(Value value);

/**
 * @brief Recover a checked vector or matrix.
 * @param value Opaque linear handle.
 * @return Immutable component storage, usable inside the same scope.
 * @throws std::logic_error For a different object, expired scope or recording.
 */
[[nodiscard]] LinearRef ReadLinear(Value value);

/**
 * @brief Create a scoped vector or matrix from homogeneous scalar handles.
 * @param rows Vector length or matrix row count.
 * @param columns Matrix width or zero for vectors.
 * @param elements Owned scalar handle sequence transferred into the recording.
 * @param kind Algebraic interpretation of the components.
 * @return Scoped aggregate handle.
 * @throws std::logic_error For invalid dimensions, scalar types or scopes.
 */
[[nodiscard]] Value PackLinear(
    std::size_t          rows,
    std::size_t          columns,
    std::vector<Value>&& elements,
    LinearKind           kind = LinearKind::PLAIN);

/**
 * @brief Index a vector or take one row of a matrix with a dynamic u32.
 * @param value Shaped handle.
 * @param index Device-side index.
 * @return Selected scalar or row, zero-filled outside the logical extent.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value LinearIndex(Value value, Value index);

/**
 * @brief Expand an overloaded primitive on at least one linear value.
 * @param op Scalar opcode from a checked operator factory.
 * @param args Operands in source order.
 * @return Scalar or shaped result of the operation.
 * @throws std::logic_error For mismatched shapes, types or unsupported operations.
 */
[[nodiscard]] Value LinearOp(Op op, std::span<const Value> args);

/**
 * @brief Resolve a Warp vector or matrix overload before legacy flat adapter arity checks.
 * @param name Unqualified Warp name.
 * @param args Borrowed graph operands.
 * @return A result for a matching shape-aware overload, otherwise no value.
 * @throws std::logic_error For an invalid constructor or mismatched operands.
 */
[[nodiscard]] std::optional<Value> TryLinear(std::string_view name, std::span<const Value> args);

/**
 * @brief Resolve spatial constructors and aggregates before flat adapter expansion.
 * @param name Unqualified Warp function name.
 * @param args Graph operands in source order.
 * @return Shaped result for a matching overload, otherwise no value.
 * @throws std::logic_error For a mismatched shape, type or recording.
 */
[[nodiscard]] std::optional<Value> TrySpatial(std::string_view name, std::span<const Value> args);

}  // namespace XOS::Parallix::Detail

#endif
