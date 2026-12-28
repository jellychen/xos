/**
 * @file array-access.h
 * @brief Route opaque array operations to the corresponding private or bound storage.
 */

#ifndef PARALLIX_CORE_NODES_ARRAY_ACCESS_H
#define PARALLIX_CORE_NODES_ARRAY_ACCESS_H

#include "array.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Distinguish scalar array views from other opaque handles.
 * @param handle Candidate value from the current recording.
 * @return True for a private array or a bounded binding alias.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsArray(Value handle);

/**
 * @brief Resolve an array predicate before scalar or componentwise selection.
 * @param condition Candidate array or regular scalar predicate.
 * @return A presence test for arrays, otherwise the original predicate.
 * @throws std::logic_error For stale or inaccessible handles.
 */
[[nodiscard]] Value ArrayCondition(Value condition);

/**
 * @brief Inspect static extents after validating scope.
 * @param handle Scoped array view.
 * @return Recorded extents in logical order.
 * @throws std::logic_error For invalid handles.
 */
[[nodiscard]] ArrayShape ArrayDimensions(Value handle);

/**
 * @brief Record the number of scalar elements in a bounded array.
 * @param handle Scoped array view.
 * @return Constant unsigned count.
 * @throws std::logic_error For invalid handles.
 */
[[nodiscard]] Value ArraySize(Value handle);

/**
 * @brief Read a bounded array using logical coordinates.
 * @param handle Scoped array view.
 * @param coordinates One unsigned index per axis.
 * @return The requested scalar or zero outside the logical bounds.
 * @throws std::logic_error For invalid handles, rank or index types.
 */
[[nodiscard]] Value ArrayAt(Value handle, std::initializer_list<Value> coordinates);

/**
 * @brief Load a private or bound element at a dynamic index.
 * @param handle Scoped array view.
 * @param index Unsigned flat index.
 * @return The typed snapshot, or zero if the access exceeds either bound.
 * @throws std::logic_error For invalid array or index handles.
 */
[[nodiscard]] Value ArrayLoad(Value handle, Value index);

/**
 * @brief Write a disjoint element when both bounds permit it.
 * @param handle Mutable array handle.
 * @param index Unsigned flat index.
 * @param value Scalar matching the element representation.
 * @throws std::logic_error For invalid handles, type mismatch or a read-only view.
 */
void ArrayStore(Value handle, Value index, Value value);

}  // namespace XOS::Parallix::Detail

#endif
