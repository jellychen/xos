/**
 * @file position-edit.h
 * @brief Computes fixed-topology deformations on private position pages.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_POSITION_EDIT_H
#define TS_SURFACE_OPERATOR_DEFORMATION_POSITION_EDIT_H

#include "surface/mesh.h"
#include "surface/property-pages.h"
#include "surface/operator/vertex-motion.h"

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

namespace XOS::TS::Surface::DeformationOps::Detail {

/**
 * @brief Replays absolute positions without retaining any caller-owned snapshot.
 * @param mesh Active mesh associated with this context.
 * @param changes Immutable start and target coordinates in their original slot order.
 * @param value Requested offset or normalized fraction.
 * @param current Last accepted parameter, unchanged on rejection.
 * @param cache Reusable buffers for a selected subset of vertices.
 * @param evaluate Computes a point from a captured entry and the requested parameter.
 */
template <class Entry, class Evaluate>
void UpdateDrag(
    Mesh&                                           mesh,
    const std::vector<Entry>&                       changes,
    float                                           value,
    float&                                          current,
    const Evaluate&                                 evaluate,
    std::shared_ptr<Surface::Detail::VertexMotion>* cache) {
    if (!std::isfinite(value) || changes.empty() || Base::Equal(current, value)) {
        return;
    }
    /*
     * The common single-vertex drag has no batch to prepare. The caller
     * controls snapshot lifetime and the position setter handles sharing.
     */
    if (changes.size() == 1) {
        const auto& entry = changes.front();
        if (Surface::Detail::VertexMotion::MoveOne(
                mesh, entry.vertex_, evaluate(entry, current), evaluate(entry, value))) {
            current = value;
        }
        return;
    }
    auto& plan = *cache;
    if (!plan) {
        plan = std::make_shared<Surface::Detail::VertexMotion>(mesh);
    } else {
        plan->Reset();
    }
    auto& motion = *plan;
    for (const auto& entry : changes) {
        if (!entry.vertex_.IsValid()) {
            continue;
        }
        if (!mesh.Available(entry.vertex_) ||
            ToGLM(mesh.GetPosition(entry.vertex_)) != evaluate(entry, current)) {
            return;
        }
        const auto p = evaluate(entry, value);
        motion.Set(entry.vertex_, Point(p.x, p.y, p.z));
    }
    if (motion.Apply()) {
        current = value;
    }
}

}

#endif
