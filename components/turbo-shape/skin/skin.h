/**
 * @file skin.h
 * @brief Builds a closed polygon soup from a skeleton.
 */

#ifndef TS_SKIN_SKIN_H
#define TS_SKIN_SKIN_H

#include "graph.h"
#include "soup/soup.h"

#include <memory>

namespace XOS::TS::Skin {

/**
 * @brief Describes the published mesh or the reason no candidate was accepted.
 */
enum class Status {
    /**
     * @brief Connected rectangular rings and local junctions.
     */
    CAGE,

    /**
     * @brief Overlapping branches were fused on a sampling grid.
     */
    REBUILT,

    /**
     * @brief Invalid section, isolated node, degenerate edge or repeated connection.
     */
    INVALID_GRAPH,

    /**
     * @brief The requested mesh or reconstruction grid exceeds the configured budget.
     */
    LIMIT,

    /**
     * @brief No candidate passed publication checks at Soup coordinate precision.
     */
    UNSAFE
};

/**
 * @brief Controls output density and bounded recovery when a junction cannot be stitched.
 */
struct Options {
    /**
     * @brief Maximum polygon count including caps and junctions.
     */
    uint32_t max_faces_ = 1000000;

    /**
     * @brief Maximum number of sampled lattice points. Zero disables approximate recovery.
     */
    uint32_t max_samples_ = 4000000;

    /**
     * @brief Upper bound on longitudinal bands per edge. One keeps the shortest cage.
     */
    uint32_t max_bands_ = 128;
};

/**
 * @brief Generates a new mesh without changing the input or previously returned meshes.
 * @param graph Borrowed skeleton, stable throughout this synchronous call.
 * @param options Mesh budget and optional contact recovery.
 * @param status Optional outcome reporting direct stitching, sampled reconstruction or failure.
 * @return Independently owned closed manifold Soup, or null on invalid or unsafe geometry.
 * @details Independent calls can run concurrently. Rebuilding may join touching components.
 * The total number of independent skeleton cycles is checked against the output genus.
 * Set max_samples_ to zero to require the original cage connectivity.
 * @throws std::bad_alloc If the requested geometry or validation buffers cannot be allocated.
 * @code
 * Skin::Graph graph;
 * auto a = graph.Add({0, 0, 0}, 0.2);
 * auto b = graph.Add({0, 0, 2}, {0.3, 0.1});
 * graph.Connect(a, b);
 * auto mesh = Skin::Build(graph);
 * @endcode
 */
[[nodiscard]] std::shared_ptr<Soup>
Build(const Graph& graph, const Options& options = {}, Status* status = nullptr);

}

#endif
