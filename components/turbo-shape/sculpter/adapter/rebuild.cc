/**
 * @file rebuild.cc
 * @brief Extract a checked mesh from a sparse field, retrying ambiguous grid placements.
 */
#include "rebuild.h"
#include "soup/soup.h"
#include "soup/doctor/doctor.h"
#include "surface/mesh.h"
#include "surface/doctor/doctor.h"
#include "surface/topology-exception.h"
#include "voxels/voxels-builder.h"
#include "convert/voxels.h"
#include <algorithm>
#include <cmath>
#include <glm/matrix.hpp>

namespace XOS::TS::Sculpter {
namespace {
using Error = RebuildResult::Error;
using Mesh  = Surface::Mesh;

/** @brief Validate the actual candidate, including lost extremities and folded output. */
std::shared_ptr<Mesh> Extract(Voxels& field, glm::vec3 span, float pitch, bool triangles = false) {
    try {
        auto mesh = triangles ? Convert::VoxelConversion::ToTriangles(&field)
                              : Convert::VoxelConversion::ToMesh(&field);
        if (!mesh || mesh->FacesCount() < 4 || !mesh->IsManifoldSurface(true)) {
            return {};
        }
        glm::vec3 lo(INFINITY), hi(-INFINITY);
        for (auto v : mesh->Vertices()) {
            auto p = Surface::ToGLM(mesh->GetPosition(v));
            lo     = glm::min(lo, p);
            hi     = glm::max(hi, p);
        }
        for (int i = 0; i < 3; ++i) {
            if (hi[i] - lo[i] < span[i] * .65f || std::abs(hi[i] - lo[i] - span[i]) > pitch * 3) {
                return {};
            }
        }
        if (Surface::Doctor::Inspect(*mesh).IsClean()) {
            return mesh;
        }
    } catch (const Surface::TopologyException&) {
        // The next lattice orientation resolves ambiguous dual edges independently.
    }
    return {};
}
}

RebuildResult Rebuild(
    const Soup&     soup,
    float           spacing,
    bool            closeOpen,
    bool            fillCavities,
    std::stop_token stop,
    glm::mat3       toLocal) {
    RebuildResult result;
    const auto    det = glm::determinant(toLocal);
    if (!std::isfinite(spacing) || spacing <= 0 || stop.stop_requested() || !std::isfinite(det) ||
        det <= 0) {
        return result;
    }
    // In preview mode classify the volume directly. An open shell is not a prerequisite error.
    if (!closeOpen) {
        std::vector<SoupDoctor::Edge> boundary;
        if (!SoupDoctor::FindOpenEdges(soup, boundary) || !boundary.empty()) {
            result.error_ = Error::OPEN;
            return result;
        }
    }
    const auto points = soup.Vertices().View();
    const auto ids    = soup.FacesIndices().View();
    const auto counts = soup.FacesVerticesCount().View();
    const auto starts = soup.FacesVerticesStart().View();
    if (points.empty() || counts.empty() || (!starts.empty() && starts.size() != counts.size())) {
        return result;
    }
    glm::vec3 lo(INFINITY), hi(-INFINITY);
    for (auto p : points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return result;
        }
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto center = (lo + hi) * .5f;
    const auto span   = hi - lo;
    const auto extent = std::max({span.x, span.y, span.z});
    const auto thin   = std::min({span.x, span.y, span.z});
    if (!(thin > 0 && std::isfinite(extent))) {
        return result;
    }
    double area   = 0;
    size_t cursor = 0;
    for (size_t f = 0; f < counts.size(); ++f) {
        const size_t first = starts.empty() ? cursor : starts[f];
        if (counts[f] < 3 || first > ids.size() || counts[f] > ids.size() - first ||
            ((f & 4095) == 0 && stop.stop_requested())) {
            return result;
        }
        cursor = first + counts[f];
        for (auto id : ids.subspan(first, counts[f])) {
            if (id >= points.size()) {
                return result;
            }
        }
        const glm::dvec3 a = points[ids[first]];
        for (size_t k = 2; k < counts[f]; ++k) {
            const glm::dvec3 b = points[ids[first + k - 1]], c = points[ids[first + k]];
            area += .5 * glm::length(glm::cross(b - a, c - a));
        }
    }
    if (starts.empty() && cursor != ids.size()) {
        return result;
    }
    // Limit the narrow band by surface area and bound individual raster columns.
    const float minimum = std::max(float(std::sqrt(area / 150000.)), extent / 512.f);
    const float maximum = std::min(extent / 12.f, thin / 3.f);
    if (!(area > 0 && minimum > 0 && std::isfinite(minimum)) || minimum > thin * .75f) {
        result.error_ = Error::BUDGET;
        return result;
    }
    const float pitch = std::clamp(spacing, minimum, std::max(minimum, maximum));
    result.error_     = fillCavities ? Error::OPEN : Error::EXTRACTION;
    // Dense fields prefer quads. Retain the original lattice for a final conforming split,
    // as a coarser grid can lose fine extremities that were present on the first pass.
    const bool      dense = area / (pitch * pitch) >= 50000.;
    Voxels          initial;
    const glm::vec3 offset = pitch * glm::vec3(.173f, .319f, .431f);
    for (int pass = 0; pass < (dense ? 4 : 3) && !stop.stop_requested(); ++pass) {
        const bool  retry  = pass == 3;
        const float size   = pass == 1 ? pitch * 1.05f : pass == 2 ? pitch * 1.23f : pitch;
        const auto  rotate = pass == 1   ? glm::mat3(0, 1, 0, 0, 0, 1, 1, 0, 0)
                             : pass == 2 ? glm::mat3(0, 0, 1, 1, 0, 0, 0, 1, 0)
                                         : glm::mat3(1.f);
        const auto  phase  = pass == 1   ? size * glm::vec3(.621f, .097f, .787f)
                             : pass == 2 ? size * glm::vec3(.422f, .753f, .256f)
                                         : offset;
        result.spacing_    = size;
        Voxels field;
        if (retry) {
            field = std::move(initial);
        } else {
            VoxelsBuilder builder;
            builder.ReserveVertices(points.size());
            builder.ReserveFaces(counts.size());
            for (auto p : points) {
                auto q = rotate * (p - center) + phase;
                builder.AddVertex(q.x, q.y, q.z);
            }
            cursor = 0;
            for (size_t i = 0; i < counts.size(); ++i) {
                const auto first = starts.empty() ? cursor : starts[i];
                builder.AddFace(&ids[first], counts[i]);
                cursor = first + counts[i];
            }
            if (stop.stop_requested()) {
                return result;
            }
            field = fillCavities ? builder.BuildSolid(size, 2) : builder.Build(size, 2);
        }
        if (field.Empty() || stop.stop_requested()) {
            continue;
        }
        result.error_ = Error::EXTRACTION;
        auto mesh     = Extract(field, rotate * span, size, retry);
        if (!retry && !mesh && !stop.stop_requested() && field.ResolveAmbiguities()) {
            mesh = Extract(field, rotate * span, size);
        }
        if (!mesh && pass == 0 && !stop.stop_requested()) {
            if (dense) {
                initial = std::move(field);
            } else {
                mesh = Extract(field, rotate * span, size, true);
            }
        }
        if (!mesh && pass == 2 && !stop.stop_requested() && field.Laplacian()) {
            static_cast<void>(field.ResolveAmbiguities());
            mesh             = Extract(field, rotate * span, size);
            result.filtered_ = bool(mesh);
        }
        if (!mesh || stop.stop_requested()) {
            continue;
        }

        for (auto v : mesh->Vertices()) {
            auto q =
                toLocal *
                (glm::transpose(rotate) * (Surface::ToGLM(mesh->GetPosition(v)) - phase) + center);
            mesh->SetPosition(v, Surface::Point(q.x, q.y, q.z));
        }

        // Confirm the final float representation after returning to object space.
        if (!stop.stop_requested() && mesh->IsManifoldSurface(true) &&
            Surface::Doctor::Inspect(*mesh).IsClean() && !stop.stop_requested()) {
            result.mesh_  = std::move(mesh);
            result.error_ = Error::NONE;
            return result;
        }
    }
    return result;
}
}
