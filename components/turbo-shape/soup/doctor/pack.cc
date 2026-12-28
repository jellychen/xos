/**
 * @file pack.cc
 * @brief Restores original polygon slots and chart-local attributes on the repaired boundary.
 */

#include "polygon-map.h"

#include "base/math/nearest.h"
#include "face-split.h"

#include <algorithm>
#include <limits>
#include <numeric>
#include <type_traits>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Assigns surviving elements their old slot wherever it is still addressable.
 * @param handles Live handles in traversal order.
 * @param original Preferred slot or an invalid index for a new element.
 */
template <class T, class Allocator, class Key>
void Restore(std::vector<T, Allocator>& handles, Key original) {
    for (size_t i = 0; i < handles.size(); ++i) {
        for (;;) {
            const auto target = original(handles[i]);
            if (target >= handles.size() || original(handles[target]) == target) {
                break;
            }
            std::swap(handles[i], handles[target]);
        }
    }
}

/**
 * @brief Attribute interpolation on one parent polygon, with explicit source corner slots.
 */
struct Sample {
    /**
     * @brief Source vertex numbers of the nearest valid triangle.
     */
    std::array<uint32_t, 3> ids_{};

    /**
     * @brief Face-local chart slots for the same three vertices.
     */
    std::array<uint32_t, 3> uv_{};

    /**
     * @brief Barycentric weights at the closest point on the owning polygon.
     */
    glm::dvec3 weights_{};

    /**
     * @brief Reconstructs barycentric weights on an intersected repair cap.
     * @param map Working geometry including the pre-cut triangle provenance.
     * @param vertex Generated cut vertex.
     * @return False if a boundary sample cannot be mapped to the original attributes.
     */
    bool ProjectCap(const PolygonMap& map, uint32_t vertex) {
        const auto found = map.cap_samples_.find(vertex);
        if (found == map.cap_samples_.end()) {
            return false;
        }
        const auto& corners = found->second;
        for (size_t i = 0; i < 3; ++i) {
            ids_[i] = map.source_vertices_[corners[i]];
            if (ids_[i] == UINT32_MAX) {
                return false;
            }
        }
        const glm::dvec3 a = map.points_[corners[0]], b = map.points_[corners[1]],
                         c = map.points_[corners[2]];
        const auto n       = glm::cross(b - a, c - a);
        const auto area    = Math::Nearest::Squared(n);
        if (!(area > 0)) {
            return false;
        }
        const auto q      = Math::Nearest::OnTriangle(glm::dvec3(map.points_[vertex]), a, b, c);
        const auto second = glm::dot(n, glm::cross(q - a, c - a)) / area;
        const auto third  = glm::dot(n, glm::cross(b - a, q - a)) / area;
        weights_          = {1 - second - third, second, third};
        return true;
    }

    /**
     * @brief Projects a new cut vertex to its owning polygon without crossing UV seams.
     * @param source Original positions and attributes.
     * @param map Original polygon layout.
     * @param faceIndex Working polygon before repair.
     * @param p Position of a generated vertex.
     * @return False when no complete triangulation of the owner is available.
     */
    bool
    Project(const Soup& source, const PolygonMap& map, uint32_t faceIndex, const glm::dvec3& p) {
        const auto begin = map.offsets_[faceIndex], end = map.offsets_[faceIndex + 1];
        Ring       ring, triangles;
        ring.reserve(end - begin);
        for (auto i = begin; i < end; ++i) {
            ring.push_back(source.FacesIndices()[map.corners_[i]]);
        }
        FaceSplit clip;
        clip.Split(source.Vertices().View(), ring, triangles);
        if (triangles.size() != 3 * (ring.size() - 2)) {
            return false;
        }

        /*
         * Work in double precision even on a float Soup. Only cut corners enter this search.
         */
        double best = std::numeric_limits<double>::infinity();
        for (size_t i = 0; i < triangles.size(); i += 3) {
            const glm::dvec3 a    = source.Vertices()[triangles[i]];
            const glm::dvec3 b    = source.Vertices()[triangles[i + 1]];
            const glm::dvec3 c    = source.Vertices()[triangles[i + 2]];
            const auto       n    = glm::cross(b - a, c - a);
            const auto       area = Math::Nearest::Squared(n);
            const auto       q    = Math::Nearest::OnTriangle(p, a, b, c);
            const auto       d    = Math::Nearest::Squared(q - p);
            if (area > 0 && d < best) {
                best = d;
                std::copy_n(triangles.data() + i, 3, ids_.data());
                const double weightB = glm::dot(n, glm::cross(q - a, c - a)) / area;
                const double weightC = glm::dot(n, glm::cross(b - a, q - a)) / area;
                weights_             = {1 - weightB - weightC, weightB, weightC};
            }
        }
        if (!std::isfinite(best)) {
            return false;
        }
        if (!map.uv_starts_.empty()) {
            for (size_t i = 0; i < 3; ++i) {
                const auto slot = std::find(ring.begin(), ring.end(), ids_[i]) - ring.begin();
                uv_[i]          = map.uv_starts_[map.source_faces_[faceIndex]] +
                         (map.corners_[begin + slot] - map.corners_[begin]);
            }
        }
        return true;
    }

    /**
     * @brief Interpolates a vertex or face-corner attribute on the selected triangle.
     * @param layer Read-only source samples.
     * @param chart Selects the source face's separate corner indices.
     * @return Attribute at the projected point.
     */
    template <class Layer>
    auto Value(const Layer& layer, bool chart = false) const {
        using T             = std::remove_cvref_t<decltype(layer[0])>;
        const auto& indices = chart ? uv_ : ids_;
        using Wide          = glm::vec<T::length(), double>;
        return T(
            Wide(layer[indices[0]]) * weights_.x + Wide(layer[indices[1]]) * weights_.y +
            Wide(layer[indices[2]]) * weights_.z);
    }
};

}

/**
 * @brief Repackages final polygons without triangulating them or discarding texture charts.
 * @param source Immutable input.
 * @param target Private candidate to validate after packing.
 * @param changes Receives the original polygons that no longer match exactly.
 * @return False when source ownership or an attribute cannot be recovered.
 */
bool PolygonMap::Pack(const Soup& source, Soup& target, Report& changes) const {
    if (source_vertices_.size() != points_.size()) {
        return false;
    }
    const bool            chart = source.HasFacesVerticesUV();
    const bool            uv    = source.HasVerticesUV();
    const bool            color = !source.VerticesColor().Empty();
    std::vector<uint32_t> outputIndex(points_.size(), UINT32_MAX);
    Ring                  vertices, order(polygons_.size()), preferred(order.size(), UINT32_MAX);
    vertices.reserve(points_.size());
    std::iota(order.begin(), order.end(), 0u);
    size_t     slots   = 0;
    bool       hasCaps = false;
    const bool hasUV   = source.HasUV();

    /*
     * Restore complete rings at their former slots before assigning new pieces. The first
     * corner remains fixed when reversing a face so that winding and UV edits stay local.
     */
    for (auto faceIndex : order) {
        const auto& [owner, ring] = polygons_[faceIndex];
        slots += ring.size();
        if (ring.size() < 3 || slots >= UINT32_MAX) {
            return false;
        }
        for (auto vertex : ring) {
            if (vertex >= outputIndex.size()) {
                return false;
            }
            if (outputIndex[vertex] == UINT32_MAX) {
                outputIndex[vertex] = 0;
                vertices.push_back(vertex);
            }
        }
        if (owner == UINT32_MAX) {
            hasCaps = true;
            continue;
        }
        if (owner >= source_faces_.size()) {
            return false;
        }
        const auto original = source_faces_[owner], first = corners_[offsets_[owner]];
        if (ring.size() != source.FacesVerticesCount()[original]) {
            continue;
        }
        bool same = true;
        for (size_t j = 0; j < ring.size(); ++j) {
            const auto id = source.FacesIndices()[first + j];
            if (points_[ring[j]] != source.Vertices()[id] || source_vertices_[ring[j]] != id) {
                same = false;
                break;
            }
        }
        if (same) {
            preferred[faceIndex] = original;
        }
    }
    Restore(vertices, [&](auto vertex) { return source_vertices_[vertex]; });
    Restore(order, [&](auto faceIndex) { return preferred[faceIndex]; });
    const auto count = vertices.size();
    target           = Soup(
        count,
        0,
        color ? count : 0,
        uv ? count : 0,
        0,
        slots,
        source.FacesVerticesStart().Empty() ? 0 : order.size(),
        order.size(),
        hasUV ? slots : 0);
    std::vector<bool> sampled(count), kept(source.FacesCount());
    for (uint32_t i = 0; i < count; ++i) {
        const auto vertex = vertices[i], id = source_vertices_[vertex];
        outputIndex[vertex]  = i;
        target.Vertices()[i] = points_[vertex];
        if (id != UINT32_MAX) {
            if (id >= source.VerticesCount()) {
                return false;
            }
            if (uv) {
                target.VerticesUv()[i] = source.VerticesUv()[id];
            }
            if (color) {
                target.VerticesColor()[i] = source.VerticesColor()[id];
            }
            sampled[i] = true;
        }
    }

    /*
     * Retain chart samples per source corner. A cap borrows the boundary texture, while
     * intersection vertices interpolate separately on each owning polygon.
     */
    bool                   needsChart = chart;
    uint32_t               offset     = 0;
    std::vector<glm::vec2> boundary;
    /*
     * An original chart is sampled directly by its corner offset. Only newly
     * capped faces need a last-incident UV lookup for the entire source.
     */
    if (hasCaps && chart) {
        boundary.resize(source.VerticesCount());
        for (uint32_t faceIndex = 0; faceIndex < source_faces_.size(); ++faceIndex) {
            const auto first = corners_[offsets_[faceIndex]];
            for (auto i = offsets_[faceIndex]; i < offsets_[faceIndex + 1]; ++i) {
                const auto slot = corners_[i];
                boundary[source.FacesIndices()[slot]] =
                    source.FacesVerticesUv()[uv_starts_[source_faces_[faceIndex]] + (slot - first)];
            }
        }
    }
    for (uint32_t i = 0; i < order.size(); ++i) {
        const auto faceIndex      = order[i];
        const auto& [owner, ring] = polygons_[faceIndex];
        const auto original       = preferred[faceIndex];
        if (owner == UINT32_MAX) {
            changes.details_.inferred_faces_.push_back(i);
        }
        if (original < kept.size()) {
            kept[original] = true;
        }
        target.FacesVerticesCount()[i] = ring.size();
        if (!target.FacesVerticesStart().Empty()) {
            target.FacesVerticesStart()[i] = offset;
        }
        for (size_t j = 0; j < ring.size(); ++j, ++offset) {
            const auto vertex = ring[j], id = outputIndex[vertex],
                       parent             = source_vertices_[vertex];
            target.FacesIndices()[offset] = id;
            if (!color && !hasUV) {
                continue;
            }
            Sample sample;
            if (parent == UINT32_MAX && (hasUV || !sampled[id])) {
                const bool projected = owner == UINT32_MAX
                                           ? sample.ProjectCap(*this, vertex)
                                           : sample.Project(source, *this, owner, points_[vertex]);
                if (!projected) {
                    return false;
                }
            }
            if (!sampled[id]) {
                if (color) {
                    target.VerticesColor()[id] = sample.Value(source.VerticesColor());
                }
                if (uv) {
                    target.VerticesUv()[id] = sample.Value(source.VerticesUv());
                }
                sampled[id] = true;
            }
            if (!hasUV) {
                continue;
            }
            glm::vec2 value{};
            if (parent == UINT32_MAX) {
                value = owner == UINT32_MAX && chart
                            ? sample.Value(boundary)
                            : sample.Value(
                                  chart ? source.FacesVerticesUv() : source.VerticesUv(), chart);
            } else if (original != UINT32_MAX) {
                value = chart ? source.FacesVerticesUv()[uv_starts_[original] + j]
                              : source.VerticesUv()[parent];
            } else if (owner == UINT32_MAX) {
                value = chart ? boundary[parent] : source.VerticesUv()[parent];
            } else {
                /*
                 * Preserve chart values on the retained corners. A new
                 * diagonal can introduce one corner from the partner face.
                 * Its measured UV is preferable to projection onto a sliver.
                 */
                const auto transfer = [&](uint32_t face) {
                    const auto first = corners_[offsets_[face]];
                    for (auto k = offsets_[face]; k < offsets_[face + 1]; ++k) {
                        const auto slot = corners_[k], old = source.FacesIndices()[slot];
                        if (old == parent || source.Vertices()[old] == points_[vertex]) {
                            value = chart ? source.FacesVerticesUv()
                                                [uv_starts_[source_faces_[face]] + (slot - first)]
                                          : source.VerticesUv()[old];
                            return true;
                        }
                    }
                    return false;
                };
                if (!transfer(owner) &&
                    (!paired_charts_.contains(owner) || !transfer(paired_charts_.at(owner)))) {
                    if (!sample.Project(source, *this, owner, points_[vertex])) {
                        return false;
                    }
                    value =
                        sample.Value(chart ? source.FacesVerticesUv() : source.VerticesUv(), chart);
                }
            }
            target.FacesVerticesUv()[offset] = value;
            needsChart |= uv && value != target.VerticesUv()[id];
        }
    }
    if (!needsChart) {
        target.FacesVerticesUv().Clear();
    }
    for (uint32_t i = 0; i < kept.size(); ++i) {
        if (!kept[i]) {
            changes.changed_faces_.push_back(i);
        }
    }
    changes.retained_faces_ = kept.size() - changes.changed_faces_.size();
    if (source.HasVerticesNormal()) {
        target.CalcVerticesNormal();
        if (!source.HasFacesNormal()) {
            target.FacesNormal().Clear();
        }
    } else if (source.HasFacesNormal()) {
        target.CalcFacesNormal();
    }
    /*
     * Retain authored face normals on exact surviving rings. A vertex normal
     * survives only if its complete incident chart survived on both meshes.
     */
    if (source.HasFacesNormal() || source.HasVerticesNormal()) {
        std::vector<bool> touched(source.VerticesCount());
        size_t            cursor = 0;
        for (size_t face = 0; face < kept.size(); ++face) {
            const auto first =
                source.FacesVerticesStart().Empty() ? cursor : source.FacesVerticesStart()[face];
            cursor = first + source.FacesVerticesCount()[face];
            if (!kept[face]) {
                for (auto corner = first; corner < cursor; ++corner) {
                    touched[source.FacesIndices()[corner]] = true;
                }
            }
        }
        for (size_t i = 0; i < order.size(); ++i) {
            const auto original = preferred[order[i]];
            if (original != UINT32_MAX) {
                if (source.HasFacesNormal()) {
                    target.FacesNormal()[i] = source.FacesNormal()[original];
                }
                continue;
            }
            for (auto vertex : polygons_[order[i]].ring_) {
                const auto id = source_vertices_[vertex];
                if (id != UINT32_MAX) {
                    touched[id] = true;
                }
            }
        }
        if (source.HasVerticesNormal()) {
            for (size_t i = 0; i < vertices.size(); ++i) {
                const auto id = source_vertices_[vertices[i]];
                if (id != UINT32_MAX && !touched[id]) {
                    target.VerticesNormal()[i] = source.VerticesNormal()[id];
                }
            }
        }
    }
    return offset == slots && target.Check();
}

}
