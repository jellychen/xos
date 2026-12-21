/**
 * @file pattern-cases.h
 * @brief Procedural shader comparisons for the constant-emission atlas.
 */

#ifndef NXR_NERION_RENDER_BENCHMARK_PATTERN_CASES_H
#define NXR_NERION_RENDER_BENCHMARK_PATTERN_CASES_H

#include "../../components/nerion-render/render.h"

#include <functional>
#include <string>

namespace XOS::Nerion::Test {

/**
 * @brief Receive the label and a snapshot retained only for the duration of the call.
 */
using PatternSink = std::function<void(const std::string&, const MeshMaterial&)>;

/**
 * @brief Supply a named texture mode, point number, coordinates and output socket.
 */
using TextureCaseSink = std::function<
    void(const std::string&, std::size_t, glm::vec3, ShaderGraph&, const ShaderLink&)>;

/**
 * @brief Bind representative type A, B and C distributions and cutoffs.
 * @param submit Synchronous consumer of each profile and test direction.
 * @throws std::exception For invalid profile data or graph wiring.
 */
void AddIesCases(const TextureCaseSink& submit);

/**
 * @brief Exercise every environment projection and filter at independent directions.
 * @param submit Synchronous consumer of each graph and its color socket.
 * @throws std::exception For invalid graph or texture bindings.
 */
void AddEnvironmentCases(const TextureCaseSink& submit);

/**
 * @brief Visit both noise outputs across every dimension and fractal mode.
 * @param submit Synchronous consumer with the live graph and sample identity.
 * @throws std::exception For a rejected texture mode or an invalid graph.
 */
void AddNoiseCases(const TextureCaseSink& submit);

/**
 * @brief Add active pattern and transformation outputs to a single reference render.
 * @param submit Synchronous consumer that retains each immutable snapshot.
 * @throws std::exception For invalid graphs or an unavailable material expression.
 */
void AddPatternCases(const PatternSink& submit);

}  // namespace XOS::Nerion::Test

#endif
