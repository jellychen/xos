/**
 * @file material.cc
 * @brief Preserves cavities and islands when additional solids pierce their boundaries.
 */

#include "material.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Confirms enclosure using a boundary sample of a nonintersecting shell.
 * @param geometry Indexed shells.
 * @param point Sample belonging to the potential child.
 * @param shell Potential enclosing shell.
 * @return True for a positive winding relative to the enclosing shell.
 */
bool Encloses(const Geometry& geometry, const Point& point, uint32_t shell) {
    Bounds ray;
    ray.Extend(point);
    ray.high_.x = std::numeric_limits<double>::infinity();
    int count   = 0;
    geometry.tree_.Overlap(ray, 0, [&](uint32_t id) {
        if (geometry.shells_[geometry.triangles_[id].owner_] == shell) {
            count += geometry.Crossing(id, point, 0);
        }
    });
    return count > 0;
}

}

/**
 * @brief Finds strict shell containment and associates each cavity with its enclosing solid.
 * @param geometry Oriented, closed candidate before intersection trimming.
 * @param map Source polygon ancestry for the candidate.
 * @param options Borrowed shell markers and winding policy.
 * @param details Receives one representative input face for each ambiguous shell.
 * @return False if the enclosing material is ambiguous or a participating shell has no volume.
 */
bool Material::Build(
    const Geometry&   geometry,
    const PolygonMap& map,
    const Options&    options,
    RepairDetails&    details) {
    const auto count = geometry.bounds_.size();
    owners_.resize(count);
    std::iota(owners_.begin(), owners_.end(), 0u);
    nested_ = false;
    if (count < 2) {
        return true;
    }

    std::vector<Edge> contacts;
    std::vector<bool> active(count);
    for (auto [i, j] : geometry.pairs_) {
        const auto a = geometry.shells_[geometry.triangles_[i].owner_];
        const auto b = geometry.shells_[geometry.triangles_[j].owner_];
        active[a] = active[b] = true;
        if (a != b) {
            contacts.push_back({std::min(a, b), std::max(a, b)});
        }
    }
    std::ranges::sort(contacts);
    contacts.erase(std::unique(contacts.begin(), contacts.end()), contacts.end());
    const auto intersects = [&](uint32_t a, uint32_t b) {
        return std::ranges::binary_search(contacts, Edge{std::min(a, b), std::max(a, b)});
    };

    /*
     * A containing box is only a broad phase. Exclude direct intersections even
     * when the two shells belong to a larger connected group of contacts.
     */
    BoxTree boxes;
    boxes.Build(geometry.bounds_);
    Ring first(count, UINT32_MAX), parent(count, UINT32_MAX);
    for (uint32_t face = 0; face < geometry.shells_.size(); ++face) {
        auto& sample = first[geometry.shells_[face]];
        if (sample == UINT32_MAX) {
            sample = geometry.offsets_[face];
        }
    }
    for (uint32_t child = 0; child < count; ++child) {
        const auto& inner = geometry.bounds_[child];
        if (geometry.volumes_[child] == 0 || !std::isfinite(geometry.volumes_[child])) {
            return false;
        }
        bool   ambiguous = false;
        Bounds corner;
        corner.Extend(inner.low_);
        boxes.Overlap(corner, 0, [&](uint32_t outer) {
            const auto& bounds = geometry.bounds_[outer];
            if (child == outer || !glm::all(glm::lessThan(bounds.low_, inner.low_)) ||
                !glm::all(glm::greaterThan(bounds.high_, inner.high_)) ||
                intersects(child, outer)) {
                return;
            }
            if (!Encloses(geometry, geometry.Get(first[child])[0], outer)) {
                return;
            }
            auto& nearest = parent[child];
            if (nearest != UINT32_MAX && intersects(nearest, outer)) {
                ambiguous = true;
            }
            if (nearest == UINT32_MAX || bounds.HalfArea() < geometry.bounds_[nearest].HalfArea()) {
                nearest = outer;
            }
            nested_ |= active[child] || active[outer];
        });
        if (ambiguous) {
            return false;
        }
    }
    if (!nested_) {
        return true;
    }

    /*
     * Ordinary enclosure alternates solids and voids. Intersecting siblings
     * can be a solid ending in a hollow wall. Classify only those pairs
     * from explicit markers or an explicitly trusted orientation.
     */
    std::vector<bool> siblings(count);
    for (auto [left, right] : contacts) {
        if (parent[left] == parent[right] && parent[left] != UINT32_MAX) {
            siblings[left] = siblings[right] = true;
        }
    }

    /*
     * Containment alone cannot distinguish a brace from a second negative
     * volume. Resolve the original face markers through triangulation, splits
     * and compaction. Never infer a second role from the first marker.
     */
    std::vector<int8_t> roles(count);
    if (std::ranges::any_of(siblings, [](bool value) { return value; })) {
        std::unordered_map<uint32_t, int8_t> hints;
        for (auto face : options.solid_faces_) {
            hints[face] = 1;
        }
        for (auto face : options.cavity_faces_) {
            hints[face] = hints.contains(face) && hints[face] > 0 ? 2 : -1;
        }
        Ring representative(count, UINT32_MAX);
        for (size_t face = 0; face < geometry.shells_.size(); ++face) {
            const auto shell = geometry.shells_[face];
            const auto owner = map.polygons_[face].owner_;
            if (!siblings[shell] || owner == UINT32_MAX) {
                continue;
            }
            const auto original   = map.source_faces_[owner];
            representative[shell] = std::min(representative[shell], original);
            if (const auto hint = hints.find(original); hint != hints.end()) {
                auto& role = roles[shell];
                role       = role && role != hint->second ? 2 : hint->second;
            }
        }
        for (size_t shell = 0; shell < count; ++shell) {
            if (!siblings[shell]) {
                continue;
            }
            auto& role = roles[shell];
            if (!role && options.trust_shell_winding_) {
                role = (geometry.volumes_[shell] < 0) == (geometry.volumes_[parent[shell]] < 0)
                           ? 1
                           : -1;
            }
            if (!role || role == 2) {
                details.ambiguous_shells_.push_back(representative[shell]);
            }
        }
        if (!details.ambiguous_shells_.empty()) {
            return false;
        }
    }
    Ring order = owners_;
    std::ranges::sort(
        order, std::greater{}, [&](uint32_t id) { return geometry.bounds_[id].HalfArea(); });
    for (auto shell : order) {
        const auto enclosing = parent[shell];
        if (enclosing == UINT32_MAX || IsCavity(enclosing)) {
            continue;
        }
        if (roles[shell] > 0) {
            continue;
        }
        owners_[shell] = enclosing;
    }
    /*
     * Two intersecting positive children entirely buried in an enclosing
     * positive solid do not identify a void. Deleting both can erase a
     * reversed cavity. Refuse the ambiguous interpretation.
     */
    for (auto [left, right] : contacts) {
        const auto common = parent[left];
        if (common != UINT32_MAX && common == parent[right] && !IsCavity(common) &&
            !IsCavity(left) && !IsCavity(right)) {
            return false;
        }
    }
    winding_.assign(count, 0);
    return true;
}

/**
 * @brief Distinguishes an internal wall from a positive component.
 * @param shell Input shell id.
 * @return True when triangles must face into the enclosed empty space.
 */
bool Material::IsCavity(uint32_t shell) const {
    return owners_[shell] != shell;
}

/**
 * @brief Tests the union of the solids after subtracting each solid's own cavities.
 * @param geometry Indexed boundary used to determine shell ownership.
 * @param point Probe on one side of a candidate fragment.
 * @param axis Positive coordinate ray direction.
 * @return True when at least one material group contains the probe.
 */
bool Material::Contains(const Geometry& geometry, const Point& point, unsigned axis) {
    Bounds ray;
    ray.Extend(point);
    ray.high_[axis] = std::numeric_limits<double>::infinity();
    geometry.tree_.Overlap(ray, 0, [&](uint32_t id) {
        const auto step = geometry.Crossing(id, point, axis);
        if (!step) {
            return;
        }
        const auto shell = geometry.shells_[geometry.triangles_[id].owner_];
        const auto owner = owners_[shell];
        if (!winding_[owner]) {
            touched_.push_back(owner);
        }
        winding_[owner] += IsCavity(shell) ? -step : step;
    });
    bool filled = false;
    for (auto owner : touched_) {
        filled |= winding_[owner] > 0;
        winding_[owner] = 0;
    }
    touched_.clear();
    return filled;
}

}
