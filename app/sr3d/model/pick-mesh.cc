/**
 * @file pick-mesh.cc
 * @brief Retain local acceleration data across camera, mode and selection changes.
 */
#include "pick-mesh.h"
#include "tessellate.h"
#include "common/threading/parallel.h"
#include <algorithm>
#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace XOS::Sr3d::Detail {
namespace {
using Common::Threading::ParallelFor;

/** @brief A collapsed seam must not invalidate the rest of an imported object. */
bool HasArea(const Cage& cage, const std::uint32_t* ids) {
    const glm::dvec3 a = cage.points_[ids[0]];
    const auto       cross =
        glm::cross(glm::dvec3(cage.points_[ids[1]]) - a, glm::dvec3(cage.points_[ids[2]]) - a);
    const double area = glm::dot(cross, cross);
    return area > 0 && std::isfinite(area);
}

/** @brief Recover valid polygons separately if one damaged ring rejected the batch. */
void Recover(const Cage& cage, std::vector<std::uint32_t>& ids, std::vector<std::uint32_t>& faces) {
    for (std::size_t i = 0; i + 1 < cage.offsets_.size(); ++i) {
        const auto ring = cage.Face(i);
        if (ring.size() == 3) {
            if (HasArea(cage, ring.data())) {
                ids.insert(ids.end(), ring.begin(), ring.end());
                faces.push_back(i);
            }
            continue;
        }
        Cage polygon;
        for (auto id : ring) {
            polygon.corners_.push_back(polygon.points_.size());
            polygon.points_.push_back(cage.points_[id]);
        }
        polygon.offsets_.push_back(ring.size());
        TS::SoupTrianglesIndicesContainer output;
        if (ring.size() < 3 || !Tessellate(polygon, output)) {
            continue;
        }
        const std::span triangles{output.Indices().Data(), output.Indices().Count()};
        for (std::size_t j = 0; j < triangles.size(); j += 3) {
            if (HasArea(polygon, triangles.data() + j)) {
                for (int k = 0; k < 3; ++k) {
                    ids.push_back(ring[triangles[j + k]]);
                }
                faces.push_back(i);
            }
        }
    }
}
}

const PartIds& PickMesh::Edges() {
    if (!edges_.empty() || cage_->corners_.empty()) {
        return edges_;
    }
    constexpr std::size_t kBlock = 4096;
    const auto            count  = cage_->offsets_.size() - 1;
    std::vector<PartIds>  runs((count + kBlock - 1) / kBlock);
    ParallelFor(std::size_t{0}, runs.size(), [&](std::size_t slot) {
        auto&      row   = runs[slot];
        const auto first = slot * kBlock, end = std::min(count, first + kBlock);
        row.reserve(cage_->offsets_[end] - cage_->offsets_[first]);
        for (auto i = first; i < end; ++i) {
            const auto face = cage_->Face(i);
            for (std::size_t j = 0; j < face.size(); ++j) {
                row.push_back(EdgeId(face[j], face[(j + 1) % face.size()]));
            }
        }
        std::sort(row.begin(), row.end());
        row.erase(std::unique(row.begin(), row.end()), row.end());
    });
    // Merge adjacent runs in parallel. A shared edge belongs to exactly one final query.
    for (std::size_t step = 1; step < runs.size(); step *= 2) {
        ParallelFor(
            std::size_t{0}, (runs.size() + 2 * step - 1) / (2 * step), [&](std::size_t slot) {
                const auto a = slot * 2 * step, b = a + step;
                if (b >= runs.size()) {
                    return;
                }
                PartIds merged;
                merged.reserve(runs[a].size() + runs[b].size());
                std::set_union(
                    runs[a].begin(),
                    runs[a].end(),
                    runs[b].begin(),
                    runs[b].end(),
                    std::back_inserter(merged));
                runs[a] = std::move(merged);
                PartIds{}.swap(runs[b]);
            });
    }
    edges_ = std::move(runs.front());
    return edges_;
}

std::shared_ptr<const TS::Occlusion> PickMesh::Surface() {
    if (surface_) {
        return surface_;
    }
    auto        tree = std::make_shared<TS::Occlusion>();
    const auto& cage = *cage_;
    if (cage.points_.empty() || cage.corners_.empty()) {
        surface_ = tree;
        return surface_;
    }
    static_assert(sizeof(glm::vec3) == 3 * sizeof(float));
    const auto build = [&](const std::uint32_t* data, std::size_t length) {
        tree->Build(glm::value_ptr(cage.points_.front()), cage.points_.size(), data, length / 3);
    };
    const auto count = cage.offsets_.size() - 1;
    faces_.clear();
    try {
        if (cage.corners_.size() == 3 * count) {
            build(cage.corners_.data(), cage.corners_.size());
            surface_ = tree;
            return surface_;
        }
        TS::SoupTrianglesIndicesContainer output;
        if (Tessellate(cage, output)) {
            build(output.Indices().Data(), output.Indices().Count());
            faces_.resize(output.Indices().Count() / 3);
            ParallelFor(
                std::size_t{0},
                count,
                [&](std::size_t i) {
                    const auto first = output.FaceIndicesStart().Data()[i] / 3;
                    const auto n     = output.FaceIndicesCount().Data()[i] / 3;
                    std::fill_n(faces_.begin() + first, n, static_cast<std::uint32_t>(i));
                },
                {.grain_size_ = 2048});
            surface_ = tree;
            return surface_;
        }
    } catch (const std::invalid_argument&) {
        // Imported STL files can contain zero-area triangles at welded seams.
    }
    std::vector<std::uint32_t> recovered;
    Recover(cage, recovered, faces_);
    build(recovered.data(), recovered.size());
    surface_ = tree;
    return surface_;
}
}
