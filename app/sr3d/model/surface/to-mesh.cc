/**
 * @file to-mesh.cc
 * @brief Preserve polygon rings and object coordinates across exact-to-mesh conversion.
 */
#include "to-mesh.h"
#include "exact.h"
#include "../topology.h"
#include "solid/held/held-kernel.h"
#include "solid/mesh/manifold-soup.h"
#include "soup/soup.h"

namespace XOS::Sr3d::Detail {

SurfaceVersion EditableSolid(const SurfaceModel& source, std::stop_token stop) {
    const auto& exact = source.exact_;
    if (!exact || exact->shapes_.empty() || !exact->curves_.empty() || stop.stop_requested()) {
        return {};
    }
    // Center in double precision before the kernel validates its final float coordinates.
    glm::dmat4 local(1.);
    local[3] = glm::dvec4(-source.origin_, 1.);
    std::vector<CAD::Body> bodies;
    bodies.reserve(exact->shapes_.size());
    for (const auto& shape : exact->shapes_) {
        const auto* body = std::get_if<CAD::Body>(&shape);
        if (!body || stop.stop_requested()) {
            return {};
        }
        if (source.origin_ == glm::dvec3(0.)) {
            bodies.push_back(*body);
            continue;
        }
        auto held = CAD::HeldKernel::Hold(*body);
        if (!held) {
            return {};
        }
        auto placed = held->Transformed(local);
        if (!placed) {
            return {};
        }
        bodies.push_back(placed->Native());
    }
    auto cage = std::make_shared<Cage>();
    {
        const auto soup = CAD::MakeManifoldSoup(bodies, stop);
        if (!soup || stop.stop_requested()) {
            return {};
        }
        const auto points = soup->Vertices().View();
        cage->points_.assign(points.begin(), points.end());
        ReadPolygons(*cage, *soup);
    }
    if (cage->corners_.empty() || stop.stop_requested()) {
        return {};
    }
    const auto evaluated = EvaluateMesh(cage, {}, stop);
    if (!evaluated || stop.stop_requested()) {
        return {};
    }
    auto result = std::make_shared<MeshVersion>(*evaluated);
    result->certified_solid_ = result;
    return result;
}

}
