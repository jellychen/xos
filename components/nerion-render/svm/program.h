/**
 * @file program.h
 * @brief Portable scalar program shared by path integration and forward translation.
 */

#ifndef NXR_NERION_RENDER_SVM_PROGRAM_H
#define NXR_NERION_RENDER_SVM_PROGRAM_H

#include "light-path-state.h"
#include "object-field.h"
#include "shading-point.h"

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <utility>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion {
class Texture;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Hold checked, straight-line material instructions in device upload order.
 * @details The first component stores the opcode, register mask, saturation
 * and destination as an exact numeric float. The remaining components hold
 * three immediate values or source indices. Reads precede destination writes.
 * Only live dependencies of the final result occupy rows.
 */
class ShaderProgram final {
public:

    /**
     * @brief Maximum instruction count per output and number of scalar lanes.
     */
    static constexpr unsigned kLimit = 512, kLanes = 16;

    /**
     * @brief Per-invocation scalar registers. Every read follows a compiler-proven write.
     */
    using Registers = std::array<float, kLanes>;

    /**
     * @brief Borrow the closure's complete texture table for the duration of one evaluation.
     * @details Entries share immutable sampler state across workers. Their indices match
     * the prefiltered mask prefix followed by views that require computed coordinates.
     */
    using ImageViews = std::span<const std::shared_ptr<const Texture>>;

    /**
     * @brief Resolve Fresnel or Layer Weight at a boundary.
     * @param code Positive external IOR or minus one minus the facing exponent.
     * @param cosine Absolute dot product of normal and incoming direction.
     * @param front True at an exterior hit.
     * @return Scalar node output before any graph arithmetic.
     */
    [[nodiscard]] static float Incidence(float code, float cosine, bool front) noexcept;

    /**
     * @brief Identify the operations and register dependencies of a specialized shader.
     * @return Binary key excluding all animatable scalar values.
     */
    [[nodiscard]] std::string_view Layout() const noexcept {
        return layout_;
    }

    /**
     * @brief Look up a real-time shader variant without rescanning the bytecode on every draw.
     * @return Precomputed hash of the instruction layout, excluding immediate operands.
     */
    [[nodiscard]] std::size_t LayoutHash() const noexcept {
        return layout_hash_;
    }

    /**
     * @brief Inspect whether the terminal explicitly returns RGB.
     * @return True when the program produces independent color channels.
     */
    [[nodiscard]] bool ReturnsColor() const noexcept;

    /**
     * @brief Evaluate a bounded program on a CPU ray.
     * @param distance Length of the current ray segment.
     * @param cosine Absolute dot product of the oriented normal and incoming direction.
     * @param front True when viewing the front of the primitive.
     * @param path Incoming ray flags and accumulated path depths. Defaults to a camera ray.
     * @param masks Prefiltered RGBA samples for the static prefix of the texture table.
     * @param camera Shading position in the active camera's right, up and forward basis.
     * @param point Geometric frame before evaluating any leaf-specific normal map.
     * @param views Texture table for explicit UV reads. Unbound indices return zero.
     * @return Final RGB result or a scalar broadcast to three channels.
     */
    [[nodiscard]] glm::vec3 Evaluate(
        float                      distance,
        float                      cosine,
        bool                       front,
        const LightPathState&      path   = {},
        std::span<const glm::vec4> masks  = {},
        glm::vec3                  camera = {},
        const ShadingPoint&        point  = {},
        ImageViews                 views  = {}) const noexcept;

    /**
     * @brief Execute validated rows and retain all live registers for multi-output programs.
     * @param rows Single-output bytecode or one linked schedule from the signal compiler.
     * @param lanes Storage private to this invocation, uninitialized on entry.
     * @param distance Length of the ray segment after clipping.
     * @param cosine Absolute oriented incident cosine.
     * @param front True on the exterior of the surface.
     * @param path Actual ray flags and depth counters.
     * @param masks Prefiltered implicit-coordinate image views.
     * @param camera Coordinates in the active camera frame.
     * @param point Unperturbed hit frame and interpolated attributes.
     * @param views Immutable image table for explicit-coordinate reads.
     * @return Terminal color for a standalone program. Shared callers use the register map.
     */
    static glm::vec3 Execute(
        std::span<const glm::vec4> rows,
        Registers&                 lanes,
        float                      distance,
        float                      cosine,
        bool                       front,
        const LightPathState&      path,
        std::span<const glm::vec4> masks,
        glm::vec3                  camera,
        const ShadingPoint&        point,
        ImageViews                 views) noexcept;

    /**
     * @brief Expose immutable rows for backend-specific storage allocation.
     * @return Borrowed span valid for the program lifetime.
     */
    [[nodiscard]] std::span<const glm::vec4> Rows() const noexcept {
        return rows_;
    }

    /**
     * @brief Query the live Geometry selectors without decoding instructions at draw time.
     * @return One bit per field, after dead code elimination.
     */
    [[nodiscard]] unsigned GeometryFields() const noexcept {
        return geometry_fields_;
    }

    /**
     * @brief Inspect the per-placement inputs used by surviving operands.
     * @return Bit set for each required scalar or transform matrix.
     */
    [[nodiscard]] unsigned ObjectFields() const noexcept {
        return object_fields_;
    }

    /**
     * @brief Inspect draw-time literal locations in program order.
     * @return Borrowed pairs of scalar destination offset and uniform source index.
     * @details The span is valid for the program lifetime. Sources after the
     * fixed placement array address named attributes in the same graph.
     */
    [[nodiscard]] std::span<const std::pair<unsigned, unsigned>> ObjectInputs() const noexcept {
        return object_inputs_;
    }

    /**
     * @brief Bind live uniforms on an independent copy without register allocation.
     * @param values Object properties frozen for this draw.
     * @param attributes Named values and geometry selectors in graph slot order.
     * @return Immutable program with the original layout and updated operands.
     */
    [[nodiscard]] std::shared_ptr<const ShaderProgram> BindObject(
        const ObjectValues&    values,
        std::span<const float> attributes) const;

private:

    /**
     * @brief Live object inputs and their packed row-component offsets.
     */
    unsigned object_fields_{};

    /**
     * @brief Destination operand and scalar source offsets for each surviving uniform.
     */
    std::vector<std::pair<unsigned, unsigned>> object_inputs_;

    /**
     * @brief Only requested vertex attributes need a mesh preparation pass.
     */
    unsigned geometry_fields_{};

    /**
     * @brief Only validated compiler output may become executable.
     */
    friend class SvmCompiler;

    /**
     * @brief Program rows sorted in dependency order after register allocation.
     */
    std::vector<glm::vec4> rows_;

    /**
     * @brief Four bytes per instruction for exact pipeline reuse across value edits.
     */
    std::string layout_;

    /**
     * @brief Hash accelerator only. Equal hashes still require an exact layout comparison.
     */
    std::size_t layout_hash_{};
};

}

#endif
