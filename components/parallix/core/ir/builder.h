/**
 * @file builder.h
 * @brief Assemble a kernel from explicit IR operations without a C++ recording callback.
 */

#ifndef PARALLIX_CORE_IR_BUILDER_H
#define PARALLIX_CORE_IR_BUILDER_H

#include "instruction.h"
#include "kernel.h"

namespace XOS::Parallix::IR {

/**
 * @brief Compile a borrowed instruction list through the same recorder as the C++ node API.
 * @param instructions Topologically ordered declarations, expressions and writes.
 * @param options Per-kernel recording and optimization policy.
 * @return Independent kernel with inferred types and the requested optimization policy.
 * @throws std::logic_error For invalid references, arities, signatures or unsupported operations.
 */
[[nodiscard]] Kernel Compile(std::span<const Instruction> instructions, KernelOptions options = {});

/**
 * @brief Own a reusable operation list. IDs remain stable as the list grows.
 */
class Builder final {
public:

    /**
     * @brief Append a declaration, expression or effect.
     * @param instruction Instruction whose data becomes owned by the builder.
     * @return Position usable as an operand in later operations of this builder.
     * @throws std::length_error If instruction identifiers would overflow.
     * @throws std::invalid_argument If an operand does not precede this instruction.
     */
    Id Add(Instruction instruction);

    /**
     * @brief Append a floating constant with its exact representation.
     * @param value Finite binary32 literal.
     * @return ID of the added expression.
     * @throws std::length_error If the identifier space is exhausted.
     */
    [[nodiscard]] Id Float(float value);

    /**
     * @brief Append an unsigned word without passing through floating-point arithmetic.
     * @param value Unsigned source bits.
     * @return Graph-local value index.
     * @throws std::length_error If the identifier space is exhausted.
     */
    [[nodiscard]] Id UInt(std::uint32_t value);

    /**
     * @brief Declare a named atomic allocation measured in unsigned words.
     * @param name Unique binding name.
     * @param count Positive word count, independent of the launch size.
     * @return Graph-local storage handle.
     * @throws std::invalid_argument For an empty name or zero length.
     */
    [[nodiscard]] Id AtomicBuffer(std::string name, std::uint32_t count);

    /**
     * @brief Declare a typed atomic array with one word per element.
     * @param name Unique binding name.
     * @param shape One to four logical extents in row-major order.
     * @param type Scalar encoding occupying at most 32 bits.
     * @return Graph-local array handle.
     * @throws std::invalid_argument For a missing name, invalid layout or wide element.
     */
    [[nodiscard]] Id AtomicBuffer(std::string name, ArrayShape shape, ScalarType type);

    /**
     * @brief Redirect one logical axis through an unsigned index table.
     * @param target Atomic storage or existing view.
     * @param table Graph-local table binding.
     * @param axis Zero-based logical axis.
     * @return A non-owning graph alias of the original storage.
     * @throws std::invalid_argument For forward references or an invalid axis.
     */
    [[nodiscard]] Id IndexedAtomic(Id target, Id table, unsigned axis = 0);

    /**
     * @brief Alias an existing binding without copying device data.
     * @param storage Source binding or fixed array.
     * @param shape One to four positive extents.
     * @param type Element encoding.
     * @param offset Optional graph ID of a dynamic word offset.
     * @return Scoped array handle.
     * @throws std::invalid_argument For forward references or an invalid shape.
     */
    [[nodiscard]] Id
    Array(Id storage, ArrayShape shape, ScalarType type, std::optional<Id> offset = {});

    /**
     * @brief Create a zero-filled array private to one thread.
     * @param shape One to four positive extents.
     * @param type Element encoding.
     * @return Scoped mutable array handle.
     * @throws std::invalid_argument For invalid dimensions or word counts.
     */
    [[nodiscard]] Id Zeros(ArrayShape shape, ScalarType type);

    /**
     * @brief Interpret low-first storage words using a precise scalar encoding.
     * @param type Desired scalar format.
     * @param low Unsigned low word ID.
     * @param high Unsigned high word ID required only for 64-bit formats.
     * @return Typed scalar handle.
     * @throws std::invalid_argument For forward references or mismatched widths.
     */
    [[nodiscard]] Id FromWords(ScalarType type, Id low, std::optional<Id> high = {});

    /**
     * @brief Extract an unsigned storage word without arithmetic conversion.
     * @param type Expected scalar format.
     * @param value Source scalar ID.
     * @param index Zero for the low word or one for the high word.
     * @return Unsigned 32-bit scalar handle.
     * @throws std::invalid_argument For forward references or an invalid index.
     */
    [[nodiscard]] Id Word(ScalarType type, Id value, unsigned index = 0);

    /**
     * @brief Invoke a named operation or declare a group of flat results.
     * @param name Unqualified operation name.
     * @param inputs Earlier operands in argument order.
     * @param results Expected component count, zero for an effect or omitted for a single handle.
     * @return Source ID for direct use or projection with Result.
     * @throws std::invalid_argument For a forward reference or an empty name.
     */
    Id Call(std::string name, std::vector<Id> inputs, std::optional<std::uint32_t> results = {});

    /**
     * @brief Select one member of a multi-result call without repeating the operation.
     * @param call Earlier call with a declared result count.
     * @param index Zero-based result index.
     * @return ID of the projected value.
     * @throws std::invalid_argument For a missing call or invalid component.
     */
    [[nodiscard]] Id Result(Id call, std::uint32_t index);

    /**
     * @brief Project a shaped handle into row-major scalar IDs without reissuing its producer.
     * @param value Earlier vector, quaternion, transform or matrix.
     * @param count Expected component count, checked at compilation.
     * @return Ordered scalar IDs.
     * @throws std::invalid_argument For an invalid reference or zero count.
     * @throws std::length_error If the source ID space is exhausted.
     */
    [[nodiscard]] std::vector<Id> Components(Id value, std::uint32_t count);

    /**
     * @brief Request all input gradients in a single reverse traversal.
     * @param output Differentiable expression.
     * @param inputs Ordered differentiation targets.
     * @param seed Matching cotangent, required for a floating output with no targets.
     * @return One ID per input in the supplied order.
     * @throws std::invalid_argument For invalid references or missing targets without a seed.
     * @throws std::length_error For an exhausted ID space.
     */
    [[nodiscard]] std::vector<Id>
    Gradients(Id output, std::span<const Id> inputs, std::optional<Id> seed = {});

    /**
     * @brief Expose the source operations before optimization.
     * @return Borrowed list valid until modification or destruction.
     */
    [[nodiscard]] std::span<const Instruction> Instructions() const noexcept {
        return instructions_;
    }

    /**
     * @brief Freeze the current instruction list without consuming it.
     * @param options Per-kernel recording and optimization policy.
     * @return Kernel suitable for Computer or TaskGraph.
     * @throws std::logic_error For invalid programs or unsupported operations.
     */
    [[nodiscard]] Kernel Compile(KernelOptions options = {}) const {
        return IR::Compile(instructions_, options);
    }

private:

    /**
     * @brief Frontend operations retained independently of any recording scope.
     */
    std::vector<Instruction> instructions_;
};

}  // namespace XOS::Parallix::IR

#endif
