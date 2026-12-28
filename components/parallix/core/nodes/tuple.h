/**
 * @file tuple.h
 * @brief Group heterogeneous graph results without allocating device storage.
 */

#ifndef PARALLIX_CORE_NODES_TUPLE_H
#define PARALLIX_CORE_NODES_TUPLE_H

#include "../ir/value.h"

#include <initializer_list>
#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Retain a fixed list of heterogeneous handles in the active recording.
 * @param elements Scoped members copied in order. Resource handles retain their identity.
 * @return Tuple supporting static indexing, Unpack and named len.
 * @throws std::logic_error For invalid members, excessive length or an invalid recording.
 */
[[nodiscard]] Value Tuple(std::span<const Value> elements);

/**
 * @brief Group an inline list of graph handles.
 * @param elements Scoped members copied in order.
 * @return Immutable tuple handle.
 * @throws std::logic_error For invalid elements or recording.
 */
[[nodiscard]] Value Tuple(std::initializer_list<Value> elements);

/**
 * @brief Copy a tuple's member handles without materializing device values.
 * @param tuple Immutable graph tuple.
 * @return Members in the original order with their original types.
 * @throws std::logic_error For a non-tuple or invalid recording.
 */
[[nodiscard]] std::vector<Value> Unpack(Value tuple);
}  // namespace XOS::Parallix

#endif
