/**
 * @file atomic-float16.h
 * @brief Record a bit-preserving narrow reduction for one atomic update.
 */

#ifndef PARALLIX_CORE_NODES_ATOMIC_FLOAT16_H
#define PARALLIX_CORE_NODES_ATOMIC_FLOAT16_H

#include "atomic.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Compute a narrow reduction in one CAS attempt using the original payloads.
 * @param op Validated addition, subtraction or BF16 extremum.
 * @param type F16 or BF16 destination.
 * @param old Typed snapshot of the current slot.
 * @param value Matching incoming scalar.
 * @return Typed replacement for the low sixteen bits.
 * @throws std::logic_error For invalid scalar snapshots or scope.
 */
[[nodiscard]] Value AtomicFloat16(AtomicOp op, ScalarType type, Value old, Value value);

}  // namespace XOS::Parallix::Detail

#endif
