/**
 * @file integer-access.h
 * @brief Connect tagged integers to primitive and scalar expansions.
 */

#ifndef PARALLIX_CORE_NODES_INTEGER_ACCESS_H
#define PARALLIX_CORE_NODES_INTEGER_ACCESS_H

#include "integer.h"
#include "../ir/node.h"

#include <initializer_list>

namespace XOS::Parallix::Detail {

/**
 * @brief Check for a recording-time type tag, leaving native u32 on its fast path.
 * @param value Candidate object.
 * @return True for a typed integer local or snapshot.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsTaggedInteger(Value value);

/**
 * @brief Recognize both native and tagged integer values.
 * @param value Candidate scalar.
 * @return True for an integer.
 * @throws std::logic_error For a stale handle.
 */
[[nodiscard]] bool IsInteger(Value value);

/**
 * @brief Inspect a validated integer without discarding its width or sign.
 * @param value Integer snapshot from the active recording.
 * @return Declared type, including native U32.
 * @throws std::logic_error For an invalid snapshot.
 */
[[nodiscard]] IntegerType IntegerTypeOf(Value value);

/**
 * @brief Test a snapshot for any nonzero bit.
 * @param value Integer expression.
 * @return Boolean predicate, including the high word at width 64.
 * @throws std::logic_error For invalid arguments.
 */
[[nodiscard]] Value IntegerTruth(Value value);

/**
 * @brief Build a constant with the same representation as a snapshot.
 * @param value Integer expression.
 * @param bits Low literal bits.
 * @return Typed integer literal.
 * @throws std::logic_error For invalid scope or type.
 */
[[nodiscard]] Value IntegerLike(Value value, std::uint64_t bits);

/**
 * @brief Count set bits without sign extension at narrow widths.
 * @param value Integer expression.
 * @return Native unsigned count.
 * @throws std::logic_error For invalid scope or type.
 */
[[nodiscard]] Value IntegerCount(Value value);

/**
 * @brief Lower fixed-arity integer operations through validated u32 nodes.
 * @param op Operation selected by a typed factory.
 * @param args Operands in graph order.
 * @return Typed handle, native predicate or an empty handle after assignment.
 * @throws std::logic_error For unsupported operations or incompatible operands.
 */
[[nodiscard]] Value IntegerOp(Op op, std::initializer_list<Value> args);

}  // namespace XOS::Parallix::Detail

#endif
