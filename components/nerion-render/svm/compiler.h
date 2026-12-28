/**
 * @file compiler.h
 * @brief Compile ray-dependent numeric graph edges to a small register machine.
 */

#ifndef NXR_NERION_RENDER_SVM_COMPILER_H
#define NXR_NERION_RENDER_SVM_COMPILER_H

#include "program.h"
#include "opcode.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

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
     * @brief Track all seven scalar inputs of a world-space intersection query.
     * @param position Origin components.
     * @param direction Direction components without implicit normalization.
     * @param length Upper bound on the ray parameter.
     * @param output Hit, self hit, distance or one of three normal components.
     * @param onlyLocal Restrict the traversal to this instance.
     * @param depth Index of the shared camera depth view, absent for scene traversal.
     * @return Virtual scalar address of the requested output.
     * @throws std::domain_error If the virtual address space is exhausted.
     */
    [[nodiscard]] SvmValue Raycast(
        const SvmChannels&      position,
        const SvmChannels&      direction,
        SvmValue                length,
        unsigned                output,
        bool                    onlyLocal,
        std::optional<unsigned> depth);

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
     * @brief Reindex texture reads before allocating the reachable closure programs.
     * @param roots All surviving virtual weight and material terminals.
     * @param count Number of texture views interned during graph traversal.
     * @param implicit Receives the number of views that need a default UV sample.
     * @return Original view indices in the order of the compact table.
     */
    [[nodiscard]] std::vector<unsigned>
    CompactMasks(std::span<const unsigned> roots, std::size_t count, std::size_t& implicit);

    /**
     * @brief Remove dead branches and assign physical lanes according to last use.
     * @param root Virtual instruction producing the selected output.
     * @return Immutable register program owned by the material snapshot.
     * @throws std::domain_error If the program exceeds portable execution limits.
     */
    [[nodiscard]] std::shared_ptr<const ShaderProgram> Finish(unsigned root) const;

private:

    /**
     * @brief Try progressively more expensive orders without changing an existing layout.
     */
    enum class Order {
        /**
         * @brief Retain the original dependency order.
         */
        ORIGINAL,
        /**
         * @brief Finish high-pressure subtrees first.
         */
        SUBTREES,
        /**
         * @brief Advance branches sharing inputs at comparable depths together.
         */
        LEVELS
    };

    /**
     * @brief Allocate a physical register program for one material output.
     * @param root Terminal address in the virtual instruction stream.
     * @param order Order in which to assign physical lanes.
     * @return Program or null when more simultaneous lanes are required.
     * @throws std::domain_error For a program exceeding the instruction limit.
     */
    [[nodiscard]] std::shared_ptr<const ShaderProgram> Allocate(unsigned root, Order order) const;

    /**
     * @brief Topological virtual instructions before physical register allocation.
     */
    std::vector<glm::vec4> code_;

    /**
     * @brief All raster queries in one material read the same camera depth view.
     */
    std::optional<unsigned> ray_depth_;
};

}

#endif
