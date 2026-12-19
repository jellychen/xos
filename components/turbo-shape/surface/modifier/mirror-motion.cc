/**
 * @file mirror-motion.cc
 * @brief Replays constrained motion on unchanged mirror topology with indexed contact checks.
 */

#include "mirror-motion.h"

#include "mirror.h"
#include "surface/algorithms/normals.h"
#include "surface/doctor/inspect-index.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::TS::Surface::Detail {

namespace {

/**
 * @brief Keeps the prepared mirror's contact and normal work local to moved vertex fans.
 * @param mesh Active private stage with all its original incidence records.
 * @param index Corresponding unmodified stage retained by PrepareTransform.
 * @param selection Exactly the original and reflected handles touched at this stage.
 * @return False on an unresolvable changed patch or incompatible normal cache.
 */
bool UpdatePatch(Mesh& mesh, const ContactIndex& index, std::span<const Vertex> selection) {
    std::vector<Face> faces;
    faces.reserve(4 * selection.size());
    for (auto v : selection) {
        for (auto f : mesh.Faces(v)) {
            faces.push_back(f);
        }
    }
    std::sort(faces.begin(), faces.end());
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    if (!Doctor::Detail::CheckMovedFaces(mesh, index, faces)) {
        return false;
    }

    /*
     * Refresh every changed face before reading it for a vertex normal.
     * Corners of affected faces include stationary neighbors of the selection.
     */
    auto normals       = mesh.GetFaceProperty<Normal>("f:normal");
    auto vertexNormals = mesh.GetVertexProperty<Normal>("v:normal");
    if (normals) {
        for (auto f : faces) {
            normals.Set(f, LocalFaceNormal(mesh, f));
        }
    }
    if (vertexNormals) {
        std::vector<Vertex> vertices;
        vertices.reserve(4 * faces.size());
        for (auto face : faces) {
            for (auto v : mesh.Vertices(face)) {
                vertices.push_back(v);
            }
        }
        std::sort(vertices.begin(), vertices.end());
        vertices.erase(std::unique(vertices.begin(), vertices.end()), vertices.end());
        for (auto v : vertices) {
            vertexNormals.Set(
                v,
                normals ? VertexNormalIfFaceNormalsValid(mesh, v, normals) : VertexNormal(mesh, v));
        }
    }
    return true;
}

}

/**
 * @brief Checks the same strict separation threshold as a fresh evaluation.
 * @param mirror Prepared modifier settings.
 * @param moved Candidate containing only selected position and normal changes.
 * @param selection Vertices modified by this drag sample.
 * @return True when none of the active reflections changes vertex correspondence.
 */
bool MirrorMotion::Compatible(
    const Mirror&           mirror,
    const Mesh&             moved,
    std::span<const Vertex> selection) const {
    const double radius = std::nextafter(.5 * mirror.merge_distance_, 0.);
    for (int i = 0; i < 3; ++i) {
        if (!mirror.axes_[i]) {
            continue;
        }
        const double center = Scalar(mirror.origin_[i]);
        const auto   side   = [&](const Point& p) {
            const double d = double(p[i]) - center;
            return (d > radius) - (d < -radius);
        };
        for (auto v : selection) {
            if (side(stages_[0].source_->GetPosition(v)) != side(moved.GetPosition(v))) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Replays fixed-weld motion without rebuilding or scanning unrelated topology.
 * @param mirror Settings used to construct the frozen stages.
 * @param moved Candidate control after clipping.
 * @param selection Changed vertices on the authored side.
 * @return Last updated stage, or null on a rejected patch.
 */
std::shared_ptr<Mesh>
MirrorMotion::Update(const Mirror& mirror, Mesh& moved, std::span<const Vertex> selection) const {
    if (!UpdatePatch(moved, stages_[0], selection)) {
        return {};
    }
    /*
     * Each reflection adds at most one new handle for each incoming handle.
     * Welded vertices occur just once in the affected set for the next stage.
     */
    unsigned remaining =
        unsigned(mirror.axes_.x) + unsigned(mirror.axes_.y) + unsigned(mirror.axes_.z);
    std::array<Vertex, 32>  local;
    std::vector<Vertex>     expanded;
    std::span<const Vertex> affected = selection;
    Vertex*                 writable = nullptr;
    if (remaining) {
        const auto capacity = selection.size() << remaining;
        if (capacity > local.size()) {
            expanded.resize(capacity);
        }
        writable = expanded.empty() ? local.data() : expanded.data();
        std::copy(selection.begin(), selection.end(), writable);
        affected = {writable, selection.size()};
    }
    std::shared_ptr<Mesh> result;
    for (int i = 0; i < 3; ++i) {
        if (!mirror.axes_[i]) {
            continue;
        }

        /*
         * A reflected copy on an earlier axis can acquire its own copy on
         * the next one. A welded vertex participates just once per stage.
         */
        const Mesh&  prior  = result ? *result : moved;
        const auto&  index  = stages_[i + 1];
        auto         next   = index.source_->MakeSnapshot();
        auto         count  = affected.size();
        const double center = Scalar(mirror.origin_[i]);
        for (size_t j = 0; j < affected.size(); ++j) {
            const auto v     = affected[j];
            const auto copy  = copies_[i][v.Index()];
            auto       point = prior.GetPosition(v);
            if (copy != v) {
                next->SetPosition(v, point);
                writable[count++] = copy;
            }
            const double delta     = double(point[i]) - center;
            const double reflected = std::fma(copy == v ? -1. : -2., delta, double(point[i]));
            if (!(std::abs(reflected) <= std::numeric_limits<Scalar>::max())) {
                return {};
            }
            point[i] = Scalar(reflected);
            next->SetPosition(copy, point);
        }

        affected = {writable, count};
        if (!UpdatePatch(*next, index, affected)) {
            return {};
        }
        result = std::move(next);
    }
    return result;
}

}
