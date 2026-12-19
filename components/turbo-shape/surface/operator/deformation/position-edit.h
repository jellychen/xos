/**
 * @file position-edit.h
 * @brief Computes fixed-topology deformations on private position pages.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_POSITION_EDIT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_POSITION_EDIT_H

#include "surface/mesh.h"
#include "surface/property-pages.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>
#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Maps the point column while preserving all custom properties and topology.
 * @tparam Transform Per-vertex mapping on immutable input coordinates.
 * @param transform Writes only the corresponding context slot, if any.
 * @return True after adopting the finite mapped positions.
 */
template <class Transform>
bool Mesh::MapPositions(const Transform& transform) {
    return EditPositions([&](VertexProperty<Point> points) {
        const size_t      slots = VerticesSize();
        const bool        dense = VerticesCount() == slots;
        std::atomic<bool> finite{true};
        Detail::EditPropertyPages(points, slots, 6, [&](size_t first, std::span<Point> page) {
            for (size_t i = 0; i < page.size(); ++i) {
                const Vertex vertex(first + i);
                if (!dense && IsDeleted(vertex)) {
                    continue;
                }

                const auto original = ToGLM(page[i]);
                const auto p        = transform(vertex, original);
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    finite.store(false, std::memory_order_relaxed);
                    break;
                }
                if (p != original) {
                    page[i] = Point(p.x, p.y, p.z);
                }
            }
        });
        return finite.load(std::memory_order_relaxed);
    });
}

}

#endif
