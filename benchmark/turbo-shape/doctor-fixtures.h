/**
 * @file doctor-fixtures.h
 * @brief Independently constructed solids and signed volume measurements.
 */

#ifndef TS_TEST_DOCTOR_FIXTURES_H
#define TS_TEST_DOCTOR_FIXTURES_H

#include "surface-sample.h"

#include <algorithm>
#include <array>

namespace XOS::TS::Test::Solids {

using namespace XOS::TS::Surface;

/**
 * @brief Appends an oriented axis-aligned box with optional missing caps.
 * @param mesh Destination surface.
 * @param low Minimum corner.
 * @param high Maximum corner.
 * @param bottom Include the bottom face.
 * @param top Include the top face.
 * @param inward Reverse all face cycles.
 */
inline void Box(
    Mesh&     mesh,
    glm::vec3 low    = {0, 0, 0},
    glm::vec3 high   = {1, 1, 1},
    bool      bottom = true,
    bool      top    = true,
    bool      inward = false) {
    std::array<Vertex, 8> v;
    for (unsigned i = 0; i < 8; ++i) {
        v[i] = mesh.AddVertex(
            (i + 1) % 4 >= 2 ? high.x : low.x,
            i % 4 >= 2 ? high.y : low.y,
            i >= 4 ? high.z : low.z);
    }
    const auto face = [&](std::vector<Vertex> ring) {
        if (inward) {
            std::reverse(ring.begin(), ring.end());
        }
        RequireSurface(mesh.AddFace(ring).IsValid(), "Failed to add a box wall");
    };
    if (bottom) {
        face({v[0], v[3], v[2], v[1]});
    }
    for (unsigned i = 0; i < 4; ++i) {
        const auto j = (i + 1) % 4;
        face({v[i], v[j], v[j + 4], v[i + 4]});
    }
    if (top) {
        face({v[4], v[5], v[6], v[7]});
    }
}

/**
 * @brief Integrates x times the outward projected area using the divergence theorem.
 * @param mesh Audited closed surface.
 * @return Signed solid volume with inward cavity material subtracted.
 */
inline double Volume(const Mesh& mesh) {
    double sum = 0;
    for (auto f : mesh.Faces()) {
        auto       h     = mesh.GetHalfedge(f);
        const auto point = [&] {
            const auto& p = mesh.GetPosition(mesh.ToVertex(h));
            h             = mesh.NextHalfedge(h);
            return glm::dvec3(p[0], p[1], p[2]);
        };
        const auto a = point();
        auto       b = point();
        do {
            const auto c = point();
            sum += (a.x + b.x + c.x) * ((b.y - a.y) * (c.z - a.z) - (c.y - a.y) * (b.z - a.z));
            b = c;
        } while (h != mesh.GetHalfedge(f));
    }
    return sum / 6;
}

}

#endif
