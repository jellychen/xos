/**
 * @file mirror-equivalence.h
 * @brief Checks oriented mirror output independently of handle order.
 */

#ifndef TS_TEST_MIRROR_EQUIVALENCE_H
#define TS_TEST_MIRROR_EQUIVALENCE_H

#include "surface-topology.h"

#include <surface/doctor/doctor.h>

#include <algorithm>
#include <vector>

namespace XOS::TS::Test {

/**
 * @brief Compares geometry in position order without relying on recovered handles.
 * @param reference Original operation on a manually expanded mesh.
 * @param actual Evaluated result after control recovery.
 */
inline void Equivalent(const Surface::Mesh& reference, const Surface::Mesh& actual) {
    using namespace Surface;
    const auto audit = Doctor::Inspect(reference);
    const auto test  = Doctor::Inspect(actual);
    RequireSurface(
        audit.IsCleanSurface() && test.IsCleanSurface() && test.IsClean() == audit.IsClean() &&
            audit.open_halfedges_.size() == test.open_halfedges_.size(),
        "Unclean evaluated surface or changed boundary count");
    CheckTopology(actual, audit.IsClean() ? 0 : -1, audit.IsClean() ? 2 : -1);
    RequireSurface(
        reference.VerticesCount() == actual.VerticesCount() &&
            reference.EdgesCount() == actual.EdgesCount() &&
            reference.FacesCount() == actual.FacesCount(),
        "Joint edit changed counts");
    std::vector<unsigned> ids(actual.VerticesSize());
    std::vector<bool>     seen(reference.VerticesSize());
    for (auto v : actual.Vertices()) {
        double distance = 1.e-5;
        Vertex match;
        for (auto u : reference.Vertices()) {
            const double d =
                glm::distance(ToGLM(actual.GetPosition(v)), ToGLM(reference.GetPosition(u)));
            if (d < distance) {
                match    = u;
                distance = d;
            }
        }
        RequireSurface(match.IsValid() && !seen[match.Index()], "Joint position differs");
        seen[match.Index()] = true;
        ids[v.Index()]      = match.Index();
    }
    const auto loops = [&](const Mesh& mesh, bool mapped) {
        std::vector<std::vector<unsigned>> all;
        for (auto f : mesh.Faces()) {
            auto& ring = all.emplace_back();
            for (auto v : mesh.Vertices(f)) {
                ring.push_back(mapped ? ids[v.Index()] : v.Index());
            }
            std::rotate(ring.begin(), std::min_element(ring.begin(), ring.end()), ring.end());
        }
        std::sort(all.begin(), all.end());
        return all;
    };
    RequireSurface(loops(reference, false) == loops(actual, true), "Joint winding differs");
}

}

#endif
