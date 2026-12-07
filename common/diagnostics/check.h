/**
 * @file check.h
 * @brief Provides invariant checks and source-aware failure reporting.
 */

#ifndef COMMON_DIAGNOSTICS_CHECK_H
#define COMMON_DIAGNOSTICS_CHECK_H

#include "source-location.h"

namespace XOS::Common::Detail {

/**
 * @brief Print an invariant failure to stderr and abort the process.
 * @param condition Stringified expression that evaluated to false.
 * @param location Site where the invariant was checked.
 */
[[noreturn]] void CheckFailed(const char* condition, SourceLocation location) noexcept;

}  // namespace XOS::Common::Detail

/**
 * @brief Evaluate an invariant exactly once and abort on failure in every build mode.
 * @param condition Expression contextually convertible to bool.
 */
#define CHECK(condition)                                                \
    (static_cast<bool>(condition) ? static_cast<void>(0)                \
                                  : ::XOS::Common::Detail::CheckFailed( \
                                        #condition, ::XOS::Common::SourceLocation::current()))

/**
 * @brief Check two operands for equality with a single evaluation of each operand.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_EQ(left, right) CHECK((left) == (right))

/**
 * @brief Check that two operands differ.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_NE(left, right) CHECK((left) != (right))

/**
 * @brief Check that the left operand orders strictly before the right operand.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_LT(left, right) CHECK((left) < (right))

/**
 * @brief Check that the left operand orders before or equal to the right operand.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_LE(left, right) CHECK((left) <= (right))

/**
 * @brief Check that the left operand orders strictly after the right operand.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_GT(left, right) CHECK((left) > (right))

/**
 * @brief Check that the left operand orders after or equal to the right operand.
 * @param left Left comparison operand.
 * @param right Right comparison operand.
 */
#define CHECK_GE(left, right) CHECK((left) >= (right))

/**
 * @brief Check a developer invariant. Release builds type-check the condition without evaluating
 * it.
 * @param condition Side-effect-free expression convertible to bool.
 */
#ifdef NDEBUG
#define DCHECK(condition) static_cast<void>(false && static_cast<bool>(condition))
#else
#define DCHECK(condition) CHECK(condition)
#endif

#endif  // COMMON_DIAGNOSTICS_CHECK_H
