/**
 * @file voxel.cc
 * @brief Rebuilds a sculpt on a sparse signed distance grid with checked history publication.
 */

#include "sculpter/sculpter.h"
#include "bridge.h"

#include "base/parallel/parallel.h"
#include "bvh/triangle-projector.h"
#include "convert/surface-mesh.h"
#include "convert/voxels.h"
#include "surface/algorithms/contact-query.h"
#include "surface/doctor/doctor.h"
#include "surface/topology-exception.h"
#include "voxels/voxels.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::TS::Sculpter {

namespace {

using Surface::Mesh;
using Surface::Point;
using XOS::TS::Detail::TriangleProjector;

/**
 * @brief Checks lattice index range and the work implied by the requested spacing.
 * @param source Checked input mesh.
 * @param size Grid spacing.
 * @return True for representable coordinates within the interactive sampling budget.
 */
bool Representable(const Mesh& source, double size) {
    constexpr double kBound   = std::numeric_limits<int>::max() - 16.;
    constexpr double kMaxArea = 16000000;
    double           area     = 0;
    for (const auto face : source.Faces()) {
        const auto       start = source.ToVertex(source.GetHalfedge(face));
        const glm::dvec3 origin(Surface::ToGLM(source.GetPosition(start)));
        glm::dvec3       last(0);
        for (auto v : source.Vertices(face)) {
            const glm::dvec3 p(Surface::ToGLM(source.GetPosition(v)));
            const auto       q = glm::abs(p);
            if (!(std::max({q.x, q.y, q.z}) < kBound * size)) {
                return false;
            }
            const auto edge = p - origin;
            area += .5 * glm::length(glm::cross(last, edge));
            last = edge;
        }
    }
    return area > 0 && area <= kMaxArea * size * size;
}

/**
 * @brief Transfers sculpt channels from closest source triangles and labels.
 * @param source Original sculpt before remeshing.
 * @param target Independent rebuilt surface with dense vertex and face indices.
 * @return False if the source channels or projection are not usable.
 */
bool Transfer(const Mesh& source, Mesh& target) {
    const auto mask   = source.GetVertexProperty<float>("v:sculpt:mask");
    const auto color  = source.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto groups = source.GetFaceProperty<int>("f:sculpt:set");
    if ((!mask && source.HasVertexProperty("v:sculpt:mask")) ||
        (!color && source.HasVertexProperty("v:topo:color")) ||
        (!groups && source.HasFaceProperty("f:sculpt:set"))) {
        return false;
    }
    auto base = target.AddVertexProperty<Point>("v:sculpt:base");
    for (auto v : target.Vertices()) {
        base.Set(v, target.GetPosition(v));
    }
    if (!mask && !color && !groups) {
        return true;
    }

    std::vector<Surface::Detail::ContactTriangle> triangles;
    std::vector<XOS::TS::Detail::Bounds>          boxes;
    if (!Surface::Detail::ContactGeometry(source, triangles, boxes) || triangles.empty()) {
        return false;
    }
    std::vector<glm::vec3> points(source.VerticesSize());
    std::vector<uint32_t>  indices;
    indices.reserve(3 * triangles.size());
    for (auto v : source.Vertices()) {
        points[v.Index()] = Surface::ToGLM(source.GetPosition(v));
    }
    for (const auto& triangle : triangles) {
        for (auto v : triangle.vertices_) {
            indices.push_back(uint32_t(v.Index()));
        }
    }
    const TriangleProjector projector(points, indices);
    if (mask || color) {
        Surface::VertexProperty<float>     masks;
        Surface::VertexProperty<glm::vec3> colors;
        if (mask) {
            masks = target.AddVertexProperty<float>("v:sculpt:mask", 0);
        }
        if (color) {
            colors = target.AddVertexProperty<glm::vec3>("v:topo:color", glm::vec3(1));
        }
        /*
         * Queries are independent. Stage results in contiguous arrays, then
         * publish serially into the COW property pages after all workers join.
         */
        const Mesh&            input = target;
        std::vector<float>     weights(mask ? input.VerticesSize() : 0);
        std::vector<glm::vec3> paint(color ? input.VerticesSize() : 0);
        std::atomic<bool>      valid = true;
        Base::ParallelFor(input.VerticesSize(), 512, [&](size_t id) {
            const Surface::Vertex v(id);
            size_t                index = 0;
            const auto hit       = projector.Project(Surface::ToGLM(input.GetPosition(v)), &index);
            const auto [a, b, c] = projector.Face(index);
            const auto   n       = glm::cross(b - a, c - a);
            const double squared = glm::dot(n, n);
            if (!(squared > 0)) {
                valid.store(false, std::memory_order_relaxed);
                return;
            }
            const double y         = glm::dot(glm::cross(hit - a, c - a), n) / squared;
            const double z         = glm::dot(glm::cross(b - a, hit - a), n) / squared;
            const auto [i, j, k]   = triangles[index].vertices_;
            const auto interpolate = [&](const auto& layer) {
                return layer[i] * float(1 - y - z) + layer[j] * float(y) + layer[k] * float(z);
            };
            if (mask) {
                weights[id] = std::clamp(interpolate(mask), 0.f, 1.f);
            }
            if (color) {
                paint[id] = interpolate(color);
            }
        });
        if (!valid.load(std::memory_order_relaxed)) {
            return false;
        }
        for (auto v : target.Vertices()) {
            if (mask) {
                masks.Set(v, weights[v.Index()]);
            }
            if (color) {
                colors.Set(v, paint[v.Index()]);
            }
        }
    }
    if (groups) {
        auto             sets  = target.AddFaceProperty<int>("f:sculpt:set", 0);
        const Mesh&      input = target;
        std::vector<int> labels(input.FacesSize());
        Base::ParallelFor(input.FacesSize(), 512, [&](size_t id) {
            const Surface::Face face(id);
            glm::dvec3          center(0);
            for (auto v : input.Vertices(face)) {
                center += glm::dvec3(Surface::ToGLM(input.GetPosition(v)));
            }
            size_t index = 0;
            (void)projector.Project(center / double(input.Valence(face)), &index);
            labels[id] = groups[triangles[index].owner_];
        });
        for (auto face : target.Faces()) {
            sets.Set(face, labels[face.Index()]);
        }
    }
    return true;
}

}

/**
 * @brief Publishes the validated isosurface and its matching spatial index together.
 * @param voxelSize Positive object-space sample spacing.
 * @return True after adding one complete history step.
 */
bool Session::VoxelRemesh(float voxelSize) {
    if (native_ || brush_ || !IsCurrent() || !(voxelSize > 0 && std::isfinite(voxelSize)) ||
        current_->VerticesSize() > size_t(std::numeric_limits<int>::max()) ||
        !Surface::Doctor::Inspect(*current_).IsClean() || !Representable(*current_, voxelSize)) {
        return false;
    }
    auto field = Convert::SurfaceMesh::ToVoxel(current_.get(), voxelSize, 2);
    if (!field || field->Empty()) {
        return false;
    }
    const auto extract = [&]() -> std::shared_ptr<Mesh> {
        try {
            auto mesh = Convert::VoxelConversion::ToMesh(field.get());
            if (mesh && mesh->FacesCount() && Surface::Doctor::Inspect(*mesh).IsClean()) {
                return mesh;
            }
        } catch (const Surface::TopologyException&) {
            /*
             * A dual edge with four incident quads cannot be linked safely.
             * Keep the failure on this branch and inspect the field below.
             */
        }
        return {};
    };
    auto result = extract();
    if (!result && field->ResolveAmbiguities()) {
        result = extract();
    }
    field.reset();
    if (!result || !Transfer(*current_, *result)) {
        return false;
    }
    auto tree = std::make_shared<Detail::VertexTree>(Detail::ImportMesh(*result));
    if (!IsCurrent() || !Publish(result, false)) {
        return false;
    }
    published_tree_ = std::move(tree);
    return true;
}

bool Session::TransferChannels(const Surface::Mesh& original, Surface::Mesh& target) {
    return Transfer(original, target);
}
}
