/**
 * @file node.h
 * @brief Describe ordered instructions and their shared value dependencies.
 */

#ifndef PARALLIX_CORE_IR_NODE_H
#define PARALLIX_CORE_IR_NODE_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Identify primitive graph operations. Library operations use CALL and RESULT.
 */
enum class Op {
    /**
     * @brief Interrupt a debugger on the lane that reached this instruction.
     */
    BREAKPOINT,

    /**
     * @brief Read one lane's word after a uniform workgroup rendezvous.
     */
    EXCHANGE,

    /**
     * @brief Publish one word to a unique address in workgroup-local storage.
     */
    GROUP_STORE,

    /**
     * @brief Read a workgroup word after a uniform synchronization point.
     */
    GROUP_LOAD,

    /**
     * @brief Order workgroup-local accesses across all physical lanes.
     */
    GROUP_BARRIER,

    /**
     * @brief Store a word in private storage, also used by the CPU phase schedule.
     */
    SPILL,

    /**
     * @brief Read one word from private storage at a checked offset.
     */
    RELOAD,

    /**
     * @brief Exact unsigned 32-bit literal.
     */
    UINT,

    /**
     * @brief Length of one logical axis.
     */
    EXTENT,

    /**
     * @brief Read-only variable-length word storage.
     */
    TABLE,

    /**
     * @brief Length of an immutable table in words.
     */
    TABLE_SIZE,

    /**
     * @brief Load an unsigned word with zero extension outside the table.
     */
    READ_WORD,

    /**
     * @brief Reinterpret an unsigned word as an IEEE single.
     */
    AS_FLOAT,

    /**
     * @brief Reinterpret an IEEE single as an unsigned word.
     */
    AS_UINT,

    /**
     * @brief Read a guarded word from device storage with relaxed ordering.
     */
    ATOMIC_LOAD,

    /**
     * @brief Unsigned remainder.
     */
    REM,

    /**
     * @brief Bitwise conjunction.
     */
    BIT_AND,

    /**
     * @brief Bitwise disjunction.
     */
    BIT_OR,

    /**
     * @brief Bitwise exclusive disjunction.
     */
    BIT_XOR,

    /**
     * @brief Logical left shift.
     */
    SHL,

    /**
     * @brief Logical right shift.
     */
    SHR,

    /**
     * @brief Length of a trailing axis, defaulting to one outside the launch rank.
     */
    PADDED_EXTENT,

    /**
     * @brief Writable unsigned storage accessed exclusively by atomic instructions.
     */
    ATOMIC_BUFFER,

    /**
     * @brief Return the previous unsigned word and perform an indivisible update.
     */
    ATOMIC,

    /**
     * @brief Truncate a finite nonnegative scalar in the u32 range.
     */
    TO_UINT,

    /**
     * @brief Read a runtime array descriptor field.
     */
    ARRAY_FIELD,

    /**
     * @brief Read a checked logical dimension of an array.
     */
    ARRAY_EXTENT,

    /**
     * @brief Current logical element index.
     */
    TID,

    /**
     * @brief Logical launch length.
     */
    COUNT,

    /**
     * @brief Single precision IEEE bit pattern.
     */
    LITERAL,

    /**
     * @brief Scalar launch argument.
     */
    PARAM,

    /**
     * @brief Read-only storage binding.
     */
    INPUT,

    /**
     * @brief Typed binding whose device representation requires a library lowering.
     */
    RESOURCE,

    /**
     * @brief Writable storage binding.
     */
    BUFFER,

    /**
     * @brief Read an indexed element at this statement.
     */
    LOAD,

    /**
     * @brief Write the current element.
     */
    STORE,

    /**
     * @brief Sum of two values.
     */
    ADD,

    /**
     * @brief Ordered difference.
     */
    SUB,

    /**
     * @brief Product of two values.
     */
    MUL,

    /**
     * @brief Fused f32 multiplication and addition with one final rounding.
     */
    FMA,

    /**
     * @brief Floating quotient.
     */
    DIV,

    /**
     * @brief Negated value.
     */
    NEG,

    /**
     * @brief Absolute value.
     */
    ABS,

    /**
     * @brief Square root.
     */
    SQRT,

    /**
     * @brief Sine in radians.
     */
    SIN,

    /**
     * @brief Cosine in radians.
     */
    COS,

    /**
     * @brief Discard the fractional part toward zero.
     */
    TRUNC,

    /**
     * @brief Round toward negative infinity.
     */
    FLOOR,

    /**
     * @brief Round toward positive infinity.
     */
    CEIL,

    /**
     * @brief Compute the tangent in radians.
     */
    TAN,

    /**
     * @brief Compute the inverse sine in radians for inputs in [-1, 1].
     */
    ASIN,

    /**
     * @brief Compute the inverse cosine in radians for inputs in [-1, 1].
     */
    ACOS,

    /**
     * @brief Compute the inverse tangent in radians.
     */
    ATAN,

    /**
     * @brief Compute the hyperbolic sine.
     */
    SINH,

    /**
     * @brief Compute the hyperbolic cosine.
     */
    COSH,

    /**
     * @brief Compute the hyperbolic tangent.
     */
    TANH,

    /**
     * @brief Compute the polar angle in radians with the vertical coordinate first.
     */
    ATAN2,

    /**
     * @brief Raise a positive base to a real power.
     */
    POW,

    /**
     * @brief Real cube root lowered after differentiation.
     */
    CBRT,

    /**
     * @brief Evaluate the error function.
     */
    ERF,

    /**
     * @brief Evaluate the complementary error function.
     */
    ERFC,

    /**
     * @brief Evaluate the inverse error function.
     */
    ERFINV,

    /**
     * @brief Evaluate the inverse complementary error function.
     */
    ERFCINV,

    /**
     * @brief Compute the natural exponential.
     */
    EXP,

    /**
     * @brief Compute the natural logarithm of a positive value.
     */
    LOG,

    /**
     * @brief Compute the base-two logarithm of a positive value.
     */
    LOG2,

    /**
     * @brief Compute the base-ten logarithm of a positive value.
     */
    LOG10,

    /**
     * @brief Smaller operand.
     */
    MIN,

    /**
     * @brief Larger operand.
     */
    MAX,

    /**
     * @brief Ordered less-than comparison.
     */
    LT,

    /**
     * @brief Ordered less-than-or-equal comparison.
     */
    LE,

    /**
     * @brief Choose between two computed values.
     */
    SELECT,

    /**
     * @brief Convert a logical index to a float.
     */
    CAST,

    /**
     * @brief Initialize mutable thread-local storage.
     */
    LOCAL,

    /**
     * @brief Snapshot a local value.
     */
    GET,

    /**
     * @brief Update a local value.
     */
    SET,

    /**
     * @brief Enter a conditional region.
     */
    IF,

    /**
     * @brief Open a dynamic loop before the condition expression.
     */
    WHILE,

    /**
     * @brief Leave a dynamic loop when its freshly computed predicate fails.
     */
    TEST,

    /**
     * @brief Iterate over the logical domain.
     */
    LOOP,

    /**
     * @brief Terminate a structured control region.
     */
    END,

    /**
     * @brief Invoke a typed extension with arbitrary arity.
     */
    CALL,

    /**
     * @brief Project one result of an extension call.
     */
    RESULT,

    /**
     * @brief Recording-only width query, frozen into a UINT before lowering or dispatch.
     */
    BLOCK_DIM,
};

/**
 * @brief One immutable operation after recording, ordered by its index in the kernel.
 */
struct Node {
    /**
     * @brief Compare the complete instruction, including exact bits and lexical scope.
     * @param other Instruction in a second frozen graph.
     * @return Whether both instructions have identical semantics.
     */
    [[nodiscard]] bool operator==(const Node& other) const noexcept = default;

    /**
     * @brief Primitive opcode.
     */
    Op op_;

    /**
     * @brief Concrete result type or void for statements.
     */
    std::string type_;

    /**
     * @brief Preceding value indices in evaluation order.
     */
    std::vector<std::size_t> inputs_;

    /**
     * @brief Literal bits, binding slot, extension index, projection or matching block endpoint.
     */
    std::size_t data_ = 0;

    /**
     * @brief Enclosing region token, zero for the root.
     */
    std::size_t block_ = 0;

    /**
     * @brief Bit mask of floating arithmetic operands whose NaN payloads must survive.
     */
    std::uint8_t nan_inputs_ = 0;
};

}  // namespace XOS::Parallix

#endif
