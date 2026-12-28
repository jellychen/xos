/**
 * @file image-programs.h
 * @brief Share texture-driven materials between the reference grids and curved scenes.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_IMAGE_PROGRAMS_H
#define NXR_BENCHMARK_NERION_RENDER_IMAGE_PROGRAMS_H

#include "../../components/nerion-render/shader/shader-graph.h"

#include <memory>

namespace XOS::Nerion::Test {

/**
 * @brief Share two asymmetric RGBA fields under both point and linear filtering.
 * @param linear Select bilinear interpolation, otherwise use the nearest texel.
 * @param cool Select the blue palette, otherwise use the red palette.
 * @return Borrowed immutable texture owner valid throughout playback.
 */
[[nodiscard]] const std::shared_ptr<const Texture>& SignalImage(bool linear, bool cool);

/**
 * @brief Output selected for a dependent lookup or its diagnostic replays.
 */
enum class LookupOutput {
    /**
     * @brief Original blend including the second lookup's alpha.
     */
    BLEND,

    /**
     * @brief Evaluate both texture reads on a pair of illuminated BSDFs.
     */
    LIT,

    /**
     * @brief Color fetched with the geometry and camera dependent UV.
     */
    FIRST,

    /**
     * @brief Color fetched after the first lookup shifts the UV.
     */
    SECOND
};

/**
 * @brief Retain every authored program and view while disabling only joint evaluation.
 * @param source Published material with two image-driven branches.
 * @return New material with its own scheduling decision and unchanged object inputs.
 * @throws std::runtime_error If compilation lost the expected layered surface.
 */
[[nodiscard]] MeshMaterial IndependentMaterial(const MeshMaterial& source);

/**
 * @brief Keep the sampled coordinate path identical in the primary frame and both replays.
 * @param seed Shared palette, sampler, wiring and blend selector.
 * @param stage Lookup or scattering stage to publish.
 * @return Independent surface graph ending at the selected stage.
 * @throws std::runtime_error If the compilation lost a dependency or baked an image.
 */
[[nodiscard]] MeshMaterial LookupStage(unsigned seed, LookupOutput stage);

/**
 * @brief Combine sampled image channels with live normals, UV coordinates and path state.
 * @param seed Stable palette, filter and wiring selector shared by the atlas and animation.
 * @return Emissive snapshot retaining its sampled image sources after graph destruction.
 * @throws std::runtime_error If the graph cannot be published.
 */
[[nodiscard]] MeshMaterial ImageSignalProgram(unsigned seed);

/**
 * @brief Sample a second texture using UVs that depend on a first filtered alpha.
 * @param seed Shared palette, sampler, wiring and blend selector.
 * @return Emission graph with two runtime lookups and no static texture sampling.
 * @throws std::runtime_error If the compilation lost a dependency or baked an image.
 */
[[nodiscard]] MeshMaterial ImageUvProgram(unsigned seed);

/**
 * @brief Illuminate two dependent image samples with diffuse, principled and glossy lobes.
 * @param seed Texture selection, sampling mode, axis permutation and lobe family.
 * @return Published material with shared runtime image bindings.
 * @throws std::runtime_error If the graph loses its layered closure or sampled images.
 */
[[nodiscard]] MeshMaterial ImageLitProgram(unsigned seed);

}

#endif
