/**
 * @file float16-adjoint.h
 * @brief Retain the floating-point operation across integer lowering during recording.
 */

#ifndef PARALLIX_CORE_IR_FLOAT16_ADJOINT_H
#define PARALLIX_CORE_IR_FLOAT16_ADJOINT_H

#include "node.h"
#include "value.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Describe one differentiable scalar conversion or narrow arithmetic operation.
 */
struct Float16Adjoint {
    /**
     * @brief Instruction producing the packed word or widened scalar.
     */
    std::size_t index_;

    /**
     * @brief Original operation before lowering.
     */
    Op op_;

    /**
     * @brief Typed arguments in evaluation order, with unused positions empty.
     */
    std::array<Value, 3> args_{};

    /**
     * @brief Typed result used for derivatives that depend on the rounded output.
     */
    Value result_;

    /**
     * @brief Form partial contributions using the precision of the original operation.
     * @param seed Output cotangent in the result format.
     * @return Contributions in argument order. An empty handle stops propagation.
     * @throws std::logic_error For unsupported operations or invalid recording scopes.
     */
    [[nodiscard]] std::array<Value, 3> Evaluate(Value seed) const;
};

}  // namespace XOS::Parallix::Detail

#endif
