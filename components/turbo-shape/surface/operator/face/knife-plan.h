/**
 * @file knife-plan.h
 * @brief Groups clipped cut segments by original face and stages their edge networks.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_KNIFE_PLAN_H
#define TS_SURFACE_OPERATOR_FACE_KNIFE_PLAN_H

#include "face-edgenet.h"
#include "knife.h"

#include "surface/algorithms/contact-index.h"

#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace XOS::TS::Surface::FaceOps::Detail {

using CutEdges = std::vector<std::array<std::uint32_t, 2>>;
using Segment  = std::array<glm::dvec3, 2>;
using Plan     = std::map<size_t, std::vector<Segment>>;
using Triangle = Surface::Detail::ContactTriangle;

/**
 * @brief Builds the search tree for a cut without comparing input triangles against one another.
 * @param source Control surface, retained for subsequent strokes.
 * @param index Independent query storage for this control surface.
 * @return True if the source polygons can be decomposed for intersection with the cutter.
 */
[[nodiscard]] bool PrepareCut(const Mesh& source, Surface::Detail::ContactIndex& index);

/**
 * @brief Converts a stored point to double precision without narrowing the scalar type.
 * @param mesh Immutable coordinate source.
 * @param v A live vertex.
 * @return Model-space coordinate.
 */
[[nodiscard]] inline glm::dvec3 Position(const Mesh& mesh, Vertex v) {
    const auto& point = mesh.GetPosition(v);
    return {point[0], point[1], point[2]};
}

/**
 * @brief Checks the Euler invariant for a subdivision that retains both sides.
 * @param before Original surface.
 * @param after Subdivided candidate.
 * @return True when the global Euler characteristic has not changed.
 */
[[nodiscard]] inline bool SameEuler(const Mesh& before, const Mesh& after) {
    const auto euler = [](const Mesh& surface) {
        return int64_t(surface.VerticesCount()) + int64_t(surface.FacesCount()) -
               int64_t(surface.EdgesCount());
    };
    return euler(before) == euler(after);
}

/**
 * @brief Evaluates an on-surface or projected stroke on an indexed source.
 * @param index Indexed original geometry.
 * @param path Model-space points.
 * @param ray Normalized parallel direction or zero.
 * @param eye Optional perspective center.
 * @param options Closure and depth policy.
 * @return Verified private version or null.
 */
[[nodiscard]] std::shared_ptr<Mesh> Stroke(
    const Surface::Detail::ContactIndex& index,
    std::span<const glm::vec3>           path,
    glm::dvec3                           ray,
    const glm::dvec3*                    eye,
    KnifeOptions                         options);

/** @brief Collect only embedded stroke edges, excluding supports and split perimeter sides. */
[[nodiscard]] std::shared_ptr<Mesh> Stroke(
    const Surface::Detail::ContactIndex& index,
    std::span<const glm::vec3> path, glm::dvec3 ray, const glm::dvec3* eye,
    KnifeOptions options, CutEdges* edges);

/**
 * @brief Computes a section from a retained or freshly indexed source.
 * @param mesh Source version to cut.
 * @param index Optional contact index of that exact version.
 * @param point Plane point.
 * @param normal Plane normal.
 * @param keep Selected half-space.
 * @param tolerance On-plane distance in model units.
 * @param status Identifies publication, a no-op or an unsafe result.
 * @return Independent candidate or null.
 */
[[nodiscard]] std::shared_ptr<Mesh> Section(
    const Mesh&                          mesh,
    const Surface::Detail::ContactIndex* index,
    glm::dvec3                           point,
    glm::dvec3                           normal,
    KnifeSide                            keep,
    double                               tolerance,
    PlaneCutStatus&                      status);

/**
 * @brief Restores only the verified internal diagonals of intersected warped polygons.
 * @param index Original triangle decomposition.
 * @param faces Original faces to inspect, extended with any appended children.
 * @param distances Signed distances by vertex slot, empty for wire edits.
 * @param force Include planar polygons as a last resort for ambiguous multi-chord sections.
 * @param refined Receives a branch only when an actual split was needed.
 * @return True after every selected polygon has a consistent decomposition.
 */
[[nodiscard]] bool RefineCutFaces(
    const Surface::Detail::ContactIndex& index,
    std::vector<Face>&                   faces,
    std::span<const double>              distances,
    bool                                 force,
    std::shared_ptr<Mesh>&               refined);

/**
 * @brief Closes all section boundaries of a previously closed solid, including holes.
 * @param mesh Unpublished half after complete face removal.
 * @param outward Cap direction toward the removed material.
 * @param resolution Length resolution of the input surface.
 * @return True if every opening was closed without a support edge.
 */
[[nodiscard]] bool CapSection(Mesh& mesh, glm::dvec3 outward, double resolution);

/**
 * @brief Subdivides one polygon by embedding a local edge network in a private candidate.
 * @param mesh Private version with all boundary and interior vertices already allocated.
 * @param face Original polygon handle.
 * @param edges Segments between existing handles.
 * @return False if a consistent planar network cannot be constructed.
 */
[[nodiscard]] bool StageNet(Mesh* mesh, Face face, std::span<const FaceEdgeNetEdge> edges);

/**
 * @brief Inserts shared boundary splits and interior intersections of the clipped wires.
 * @param source Immutable original geometry and attribute charts.
 * @param candidate Unpublished COW branch.
 * @param plan Nonempty sets of clipped segments.
 * @param triangles Original face decomposition for interpolation.
 * @return True if every requested segment is part of the final network.
 */
[[nodiscard]] bool
Embed(const Mesh& source, Mesh& candidate, const Plan& plan, std::span<const Triangle> triangles,
      CutEdges* edges);

}

#endif
