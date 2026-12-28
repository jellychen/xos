/**
 * @file tuple-access.h
 * @brief Access tuple metadata from indexing and named dispatch.
 */

#ifndef PARALLIX_CORE_NODES_TUPLE_ACCESS_H
#define PARALLIX_CORE_NODES_TUPLE_ACCESS_H

#include "tuple.h"

#include <memory>

namespace XOS::Parallix::Detail {

/**
 * @brief Return shared member storage, checking visibility for recognized tuples.
 * @param value Scalar or object in the active program.
 * @return Immutable members or a null pointer for other types.
 * @throws std::logic_error For a tuple outside its defining region or an invalid recording.
 */
[[nodiscard]] std::shared_ptr<const std::vector<Value>> ReadTuple(Value value);
}  // namespace XOS::Parallix::Detail

#endif
