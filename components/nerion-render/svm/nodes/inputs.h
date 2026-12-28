/**
 * @file inputs.h
 * @brief Typed operands for the native surface compiler.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_INPUTS_H
#define NXR_NERION_RENDER_SVM_NODES_INPUTS_H

#include "volume-coefficients.h"
#include "cell-pattern.h"
#include "checker-binding.h"
#include "partial-vector.h"
#include "radial-tiling.h"
#include "world-coordinates.h"
#include "../../shader/shader-node.h"
#include "../../scene/material/standard.h"

#include <glm/vec4.hpp>

#include <span>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Value of one lowered node. Image samples remain deferred until the actual ray hit.
 */
using Operand = std::variant<
    float,
    Color,
    glm::vec3,
    glm::vec4,
    VoronoiSample,
    WorldCoordinates,
    RadialSegment,
    PartialVector,
    TextureCoordinates,
    CheckerBinding,
    std::shared_ptr<const Texture>,
    std::shared_ptr<MeshStandardMaterial>,
    VolumeCoefficients,
    std::monostate>;

/**
 * @brief Identify compiled operands that depend on the surface sample.
 * @param value Resolved producer, including deferred programs and images.
 * @return True when the producer cannot be folded into a literal.
 */
[[nodiscard]] inline bool VariesPerSample(const Operand& value) noexcept {
    return std::holds_alternative<std::monostate>(value) ||
           std::holds_alternative<TextureCoordinates>(value) ||
           std::holds_alternative<CheckerBinding>(value) ||
           std::holds_alternative<std::shared_ptr<const Texture>>(value);
}

/**
 * @brief Read a node after all of its producers have been compiled.
 * @details The caller owns the node and the entire prefix of lowered operands.
 */
struct Inputs {
    /**
     * @brief Current node and earlier outputs indexed by dense link identity.
     */
    const ShaderNode&        node_;
    std::span<const Operand> values_;

    /**
     * @brief Reject unsupported overrides instead of silently shading a different graph.
     * @param sockets Supported input identifiers.
     * @param properties Supported node settings.
     * @throws std::domain_error For any unhandled setting or link.
     */
    void Require(
        std::initializer_list<std::string_view> sockets,
        std::initializer_list<std::string_view> properties = {}) const;

    /**
     * @brief Evaluate a uniform factor, honoring an incoming link before its default.
     * @param name Socket identifier.
     * @param fallback Default from the shader schema.
     * @return Finite scalar.
     * @throws std::domain_error For a varying or incompatible input.
     */
    [[nodiscard]] float Scalar(std::string_view name, float fallback) const;

    /**
     * @brief Decode the validated dimensionality of a procedural texture.
     * @return Number of axes, from one through four. Unset fields use three axes.
     */
    [[nodiscard]] int Dimensions() const noexcept;

    /**
     * @brief Resolve an authored constant mapping vector.
     * @param name Input identifier.
     * @param fallback Default from the shader catalog.
     * @param missing Optional accumulator for undefined geometric axes, borrowed for this read.
     * @return Finite coordinates in UV units, radians or scale factors.
     * @throws std::domain_error For varying vectors.
     */
    [[nodiscard]] glm::vec3
    Vector(std::string_view name, glm::vec3 fallback, unsigned* missing = nullptr) const;

    /**
     * @brief Decide whether a point mapping preserves the primary UV plane.
     * @return True for a UV source with no third-axis translation or tilt.
     * @throws std::domain_error If the connected transform parameters are not uniform.
     */
    [[nodiscard]] bool PlanarMapping() const;

    /**
     * @brief Recover a texture coordinate source from a linked Vector input.
     * @return Affine UV mapping copied from its producer.
     * @throws std::domain_error For missing or non-UV inputs.
     */
    [[nodiscard]] TextureCoordinates Coordinates() const;

    /**
     * @brief Resolve a linear color or a deferred image sample.
     * @param name Socket identifier.
     * @param map Receives the texture binding if present.
     * @param fallback Default linear color.
     * @return Constant multiplier with unit alpha.
     * @throws std::domain_error For unsupported color expressions.
     */
    [[nodiscard]] Color Tint(
        std::string_view                name,
        std::shared_ptr<const Texture>& map,
        Color                           fallback = {1, 1, 1, 1}) const;

    /**
     * @brief Read a previously compiled surface closure.
     * @param name Closure input identifier.
     * @return Borrowed operand valid until the next node is compiled.
     * @throws std::domain_error If the input has no supported closure.
     */
    [[nodiscard]] const MeshStandardMaterial& Surface(std::string_view name) const;

    /**
     * @brief Read a property with its immutable default.
     * @tparam T Declared property type.
     * @param name Property name.
     * @param fallback Default for an unset property.
     * @return Property value copied for immediate use.
     */
    template <typename T>
    [[nodiscard]] T Property(std::string_view name, const T& fallback) const {
        const auto found = node_.properties_.find(name);
        return found == node_.properties_.end() ? fallback : std::get<T>(found->second);
    }
};

}

#endif
