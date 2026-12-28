/**
 * @file operator.h
 * @brief Define extensible, typed operation contracts independently of backend availability.
 */

#ifndef PARALLIX_CORE_IR_OPERATOR_H
#define PARALLIX_CORE_IR_OPERATOR_H

#include <string>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Describe the observable state touched by an operation.
 */
enum class Effect {
    /**
     * @brief Only explicit inputs affect the result.
     */
    PURE,

    /**
     * @brief Observe mutable storage or query state.
     */
    READ,

    /**
     * @brief Modify storage owned by the caller.
     */
    WRITE,

    /**
     * @brief Perform an indivisible read and update.
     */
    ATOMIC,

    /**
     * @brief Synchronize participating lanes.
     */
    BARRIER,

    /**
     * @brief Preserve an opaque effect such as a native call or a diagnostic.
     */
    EXTERNAL,
};

/**
 * @brief Identify the participants required by the algorithm.
 */
enum class Scope {
    /**
     * @brief One logical invocation.
     */
    THREAD,

    /**
     * @brief A hardware subgroup.
     */
    SUBGROUP,

    /**
     * @brief An entire workgroup.
     */
    BLOCK,

    /**
     * @brief A device-wide task boundary.
     */
    DEVICE,

    /**
     * @brief Host dispatch or resource lifetime management.
     */
    HOST,
};

/**
 * @brief Describe a concrete operator overload. Aggregate initialization owns all strings.
 * Type keys include precision, shape, address space and reference qualifiers.
 * Opaque operations must be lowered before execution.
 */
struct Operator {
    /**
     * @brief Stable operation name, including any library namespace.
     */
    std::string name_;

    /**
     * @brief Ordered operand type keys, including resource and reference types.
     */
    std::vector<std::string> inputs_;

    /**
     * @brief Independent result types. Empty for statements.
     */
    std::vector<std::string> outputs_;

    /**
     * @brief Conservative memory and synchronization contract.
     */
    Effect effect_ = Effect::EXTERNAL;

    /**
     * @brief Minimum required participation.
     */
    Scope scope_ = Scope::THREAD;

    /**
     * @brief Optional registered reverse rule. Empty makes no gradient promise.
     */
    std::string adjoint_{};

    /**
     * @brief Optional target feature or implementation constraint.
     */
    std::string capability_{};

    /**
     * @brief Optional replay rule for a nondeterministic forward operation.
     */
    std::string replay_{};
};

}  // namespace XOS::Parallix

#endif
