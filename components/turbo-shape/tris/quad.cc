/**
 * @file quad.cc
 * @brief Builds a quadrilateral surface from a triangle mesh and publishes complete results.
 */

#include "quad.h"

#include "quad-resample.h"
#include "surface/algorithms/decimation.h"
#include "surface/algorithms/features.h"
#include "surface/manifold/builder.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace XOS::TS {
namespace {
using Detail::Grid::Field;

/**
 * @brief Reduces the triangle graph before assigning integer lengths to the grid patches.
 * @param field Oriented triangles and positions replaced only after successful decimation.
 * @param limit Target number of retained vertices.
 * @param sharp Whether to preserve edges at angles above sixty degrees.
 * @param boundary Whether to mark open contours as features.
 * @return True if the reduced graph contains nonempty triangles.
 */
bool Coarsen(Field& field, size_t limit, bool sharp, bool boundary) {
    Surface::Mesh              mesh;
    Surface::Manifold::Builder builder(&mesh);
    builder.BeginSurface();
    for (const auto& p : field.points_) {
        builder.AddVertex(p.x, p.y, p.z);
    }
    const auto& ids = field.corners_;
    for (size_t i = 0; i < ids.size(); i += 3) {
        builder.AddTriangle(
            Surface::Vertex(ids[i]), Surface::Vertex(ids[i + 1]), Surface::Vertex(ids[i + 2]));
    }
    builder.EndSurface(true);
    if (mesh.FacesCount() != ids.size() / 3) {
        return false;
    }
    if (sharp) {
        Surface::DetectFeatures(mesh, 60);
    }
    if (boundary) {
        Surface::DetectBoundary(mesh);
    }
    Surface::Decimate(mesh, limit, 0, 0, 0, 0);
    if (!mesh.FacesCount()) {
        return false;
    }

    Field reduced;
    reduced.points_.reserve(mesh.VerticesSize());
    reduced.corners_.reserve(3 * mesh.FacesCount());
    for (const auto v : mesh.Vertices()) {
        const auto& p = mesh.GetPosition(v);
        reduced.points_.emplace_back(p[0], p[1], p[2]);
    }

    for (const auto f : mesh.Faces()) {
        for (const auto v : mesh.Vertices(f)) {
            reduced.corners_.push_back(v.Index());
        }
    }
    field = std::move(reduced);
    return true;
}
}

/**
 * @brief Holds shared ownership of the input across conversions.
 * @param tris Triangle geometry to remesh.
 * @throws std::runtime_error If the input is null.
 */
TrisQuad::TrisQuad(std::shared_ptr<Tris> tris) : tris_(std::move(tris)) {
    if (!tris_) {
        throw std::runtime_error("Missing triangle input");
    }
}

/**
 * @brief Constructs the grid in temporary storage before publishing the output.
 * @param targetFaces Positive target number of quads.
 * @param preserveSharp Whether to lock crease directions.
 * @param preserveBoundary Whether to constrain open boundaries.
 * @param adaptiveScale Whether to shorten the local grid interval near changes of normal.
 * @param minimumCostFlow Whether to minimize total grid distortion during integer assignment.
 * @return True if a complete quadrilateral surface was produced.
 */
bool TrisQuad::Convert(
    int  targetFaces,
    bool preserveSharp,
    bool preserveBoundary,
    bool adaptiveScale,
    bool minimumCostFlow) {
    soup_.reset();

    /*
     * Limit.
     */
    constexpr auto kLimit   = std::numeric_limits<uint32_t>::max();
    const auto&    vertices = tris_->Vertices();
    if (vertices.empty() || vertices.size() >= kLimit || targetFaces <= 0 ||
        uint32_t(targetFaces) > kLimit / 4) {
        return false;
    }

    /*
     * Borrow already indexed inputs. Expanded triangle buffers need one index per corner.
     */
    std::vector<uint32_t>     sequential;
    std::span<const uint32_t> indices = tris_->Indices();
    if (indices.empty()) {
        sequential.resize(vertices.size());
        std::iota(sequential.begin(), sequential.end(), 0u);
        indices = sequential;
    }
    if (indices.size() % 3 || indices.size() >= kLimit ||
        std::any_of(indices.begin(), indices.end(), [&](auto i) { return i >= vertices.size(); })) {
        return false;
    }
    Field field;
    field.points_.assign(vertices.begin(), vertices.end());
    field.corners_.assign(indices.begin(), indices.end());
    const auto prepare = [&] {
        return field.Prepare(targetFaces, preserveSharp, preserveBoundary, adaptiveScale);
    };
    if (!prepare()) {
        return false;
    }
    Detail::TriangleProjector source(vertices, indices);
    auto                      patches = field.Rectangles();
    const bool                regular = !patches.empty();
    if (!regular) {
        /*
         * Each matched pair contributes four cells when singular patches require
         * edge splits. Keep enough vertices for the smallest closed component.
         */
        const size_t limit = std::max(6, targetFaces / 4 + 2);
        if (field.points_.size() > limit &&
            Coarsen(field, limit, preserveSharp, preserveBoundary) && !prepare()) {
            return false;
        }
        field.Optimize();
        patches = field.Extract(minimumCostFlow);
    }
    soup_ =
        Detail::Grid::Resample(source, field, patches, preserveSharp, preserveBoundary, regular);
    return soup_ != nullptr;
}

/**
 * @brief Retrieves the last completed conversion.
 * @return Shared output, or null before a successful conversion.
 */
std::shared_ptr<Soup> TrisQuad::GetSoup() const {
    return soup_;
}
}
