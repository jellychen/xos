/**
 * @file profile-mesh.h
 * @brief Shares adaptive edge samples between cylindrical profiles and adjacent patches.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_PROFILE_MESH_H
#define TS_SOLID_TESSELLATION_PROFILE_MESH_H

#include "solid/topo/boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Canonical positions shared by face-local normal and texture streams.
 */
struct Seams {
    /**
     * @brief Source coordinates for all topological vertices and sampled spatial edges.
     */
    std::vector<glm::dvec3> points_;

    /**
     * @brief Weld indices on each edge, ordered by increasing curve parameter.
     */
    std::vector<std::vector<unsigned>> edges_;

    /**
     * @brief Largest chord bound among unstructured edge intervals.
     */
    double deviation_ = 0.;
};

/**
 * @brief Subdivides an unstructured boundary using its positive homogeneous control hull.
 * @param curve Exact spatial edge.
 * @param edge Increasing weld indices starting at the first vertex.
 * @param seams Common sampled coordinates.
 * @param options Maximum chord deviation and triangle budget.
 * @return True after adding all interior stations.
 */
[[nodiscard]] bool TraceProfile(
    const Curve&               curve,
    std::vector<unsigned>&     edge,
    Seams&                     seams,
    const TessellationOptions& options);

/**
 * @brief Triangulates one stepped cylindrical wall and samples its shared flat rim.
 * @param shell Verified boundary.
 * @param face Profiled face index.
 * @param seams Spatial points and their canonical indices.
 * @param options Requested tolerances and resource limits.
 * @param mesh Packed destination, including weld and face attributes.
 * @return Success for a complete strip without skipped profile edges.
 */
[[nodiscard]] MeshStatus MeshProfile(
    const Boundary&            shell,
    unsigned                   face,
    Seams&                     seams,
    const TessellationOptions& options,
    RenderMesh&                mesh);

}

#endif
