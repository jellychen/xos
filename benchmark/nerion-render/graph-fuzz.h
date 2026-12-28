/**
 * @file graph-fuzz.h
 * @brief Deterministic differential tests for graph publication and CPU material execution.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_GRAPH_FUZZ_H
#define NXR_BENCHMARK_NERION_RENDER_GRAPH_FUZZ_H

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Test two revisions of each graph against an independent arithmetic reference.
 * @details The first failure can be replayed with its seed, count one and the original depth.
 * @param directory Destination for graph-fuzz.json and the first failing recipe.
 * @param first First topology seed, inclusive.
 * @param count Number of successive seeds to exercise.
 * @param depth Random scalar or vector stages per graph, subject to SVM capacity.
 * @throws std::invalid_argument If the range is empty, wraps or the depth is invalid.
 * @throws std::runtime_error If a graph fails to compile, changes layout or differs numerically.
 */
void StressGraphPrograms(
    const std::filesystem::path& directory,
    unsigned                     first,
    unsigned                     count,
    unsigned                     depth);

}

#endif
