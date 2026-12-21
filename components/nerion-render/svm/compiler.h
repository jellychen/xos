/**
 * @file compiler.h
 * @brief Compile ray-dependent numeric graph edges to a small register machine.
 */

#ifndef NXR_NERION_RENDER_SVM_COMPILER_H
#define NXR_NERION_RENDER_SVM_COMPILER_H

#include "program.h"
#include "opcode.h"

#include <array>
#include <memory>
#include <string_view>
#include <variant>

namespace XOS::Nerion::Detail {

/**
 * @brief A literal or a virtual instruction index, distinguished before register allocation.
 */
using SvmValue = std::variant<float, unsigned>;

/**
 * @brief Components of a color, vector or broadcast scalar in the material compiler.
 */
using SvmChannels = std::array<SvmValue, 3>;

/**
 * @brief Build one virtual instruction per shared output before allocating physical lanes.
 * @details The authoring graph has already been cycle checked and sorted. Uniform inputs
 * remain literal values and do not occupy lanes, even when an artist animates them.
 */
class SvmCompiler final {
public:

    /**
     * @brief Record an arithmetic operation, folding purely literal arithmetic.
     * @param op Device instruction.
     * @param a First operand.
     * @param b Optional second operand.
     * @param c Optional third operand.
     * @param clamp Saturate the result before further operations.
     * @return Literal value or virtual instruction address.
     * @throws std::domain_error If the virtual address space is exhausted.
     */
    [[nodiscard]] SvmValue
    Emit(SvmOp op, SvmValue a, SvmValue b = 0.f, SvmValue c = 0.f, bool clamp = false);

    /**
     * @brief Lower geometric vector arithmetic into scalar expressions.
     * @param operation Vector Math operation.
     * @param a First vector.
     * @param b Optional second vector.
     * @param c Optional third vector.
     * @param scale Scale or index of refraction.
     * @return Component expressions or a broadcast dot product, length or distance.
     * @throws std::domain_error For an unsupported operation.
     */
    [[nodiscard]] SvmChannels Vector(
        std::string_view   operation,
        const SvmChannels& a,
        const SvmChannels& b,
        const SvmChannels& c,
        SvmValue           scale);

    /**
     * @brief Produce a scalar or RGB terminal for a closure input.
     * @param channels Three component expressions in output order.
     * @return Virtual index of the terminal.
     * @throws std::domain_error If the virtual address space is exhausted.
     */
    [[nodiscard]] unsigned Terminal(const SvmChannels& channels);

    /**
     * @brief Recover the inputs of an intermediate closure before register allocation.
     * @param root A previous Terminal result owned by this compiler.
     * @return Scalar broadcast or the three virtual operands of the RGB terminal.
     */
    [[nodiscard]] SvmChannels Components(unsigned root) const noexcept;

    /**
     * @brief Remove dead branches and assign physical lanes according to last use.
     * @param root Virtual instruction producing the selected output.
     * @return Immutable register program owned by the material snapshot.
     * @throws std::domain_error If the program exceeds portable execution limits.
     */
    [[nodiscard]] std::shared_ptr<const ShaderProgram> Finish(unsigned root) const;

private:

    /**
     * @brief Topological virtual instructions before physical register allocation.
     */
    std::vector<glm::vec4> code_;
};

}

#endif
