/**
 * @file closure-table.h
 * @brief Translate immutable surface programs to forward storage records.
 */

#ifndef NXR_RENDER_SVM_FORWARD_CLOSURE_TABLE_H
#define NXR_RENDER_SVM_FORWARD_CLOSURE_TABLE_H

#include "texture-atlas.h"

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <map>

namespace XOS::Nerion {
struct MeshStandardParameters;

namespace Detail {
struct ClosureSet;
struct SignalOutputs;
struct ViewResponse;

/**
 * @brief Material tags in the first angular control. The interval (-1, 0)
 * excludes all physical IORs and encoded facing exponents.
 */
inline constexpr float kForwardClosureList   = -0.75f;
inline constexpr float kForwardSingleProgram = -0.875f;

/**
 * @brief Encode portable material rows without losing float precision.
 * @param rows Nonempty instruction and parameter data.
 * @return Linear RGBA8 texture containing one float per texel.
 * @throws std::length_error If the records exceed the portable texture dimensions.
 */
[[nodiscard]] std::shared_ptr<const Texture> ForwardProgramImage(std::span<const glm::vec4> rows);

/**
 * @brief Append scattering and view-dependent inputs for a single forward surface.
 * @param surface Standard parameters or null for a native non-standard material.
 * @param rows Shared forward storage.
 * @param camera Shorter closure programs when camera predicates can be folded.
 * @param outputs Optional shared register selection instead of embedded channel instructions.
 * @return Signed one-based response offset and dielectric reflectance.
 */
[[nodiscard]] glm::vec2 PackForwardResponse(
    const MeshStandardParameters* surface,
    std::vector<glm::vec4>&       rows,
    const ViewResponse*           camera  = nullptr,
    const SignalOutputs*          outputs = nullptr);

/**
 * @brief Reuse image uploads across edits and closure rows across instances in a frame.
 */
class ForwardClosureTable {
public:

    using Binding = std::pair<float, std::array<std::shared_ptr<const Texture>, 4>>;

    /**
     * @brief Reset transient row addresses and begin tracking live images for this frame.
     */
    void BeginFrame();

    /**
     * @brief Append one surface graph and relocate mask operands to their UV records.
     * @param set Published graph snapshot with independent scattering leaves.
     * @param rows Shared forward storage for this frame.
     * @return One-based table address and four image bindings.
     * @throws std::length_error If the table or texture pages exceed device limits.
     */
    [[nodiscard]] Binding Pack(const ClosureSet& set, std::vector<glm::vec4>& rows);

    /**
     * @brief Retire pages no longer referenced by a visible draw.
     */
    void EndFrame();

private:

    /**
     * @brief Immutable image identity determines packing independently of material parameters.
     */
    std::map<std::vector<std::shared_ptr<const Texture>>, ForwardTextureAtlas> atlases_;

    /**
     * @brief The owning snapshots outlive all row lookups during command recording.
     */
    std::unordered_map<const ClosureSet*, Binding> bindings_;

    /**
     * @brief Current submission number.
     */
    std::uint64_t frame_{};
};

}
}

#endif
