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

namespace XOS::TS::Surface::DeformationOps::Detail {

/**
 * @brief Applies an independent per-vertex operation without exposing partial writes.
 * @param source Manifold input, retained until the candidate is checked.
 * @param transform Computes a new point and may write only the corresponding context slot.
 * @return Private snapshot or null if any mapped position is nonfinite.
 * @details Use TryCommitPositions for topology, triangulation and global contact checks.
 */
template <class Transform>
std::shared_ptr<Mesh> MapPositions(const Mesh& source, const Transform& transform) {
    auto              candidate = source.MakeSnapshot();
    const auto        points    = candidate->GetVertexProperty<Point>("v:point");
    const size_t      slots     = source.VerticesSize();
    const bool        dense     = source.VerticesCount() == slots;
    std::atomic<bool> finite{true};
    Surface::Detail::EditPropertyPages(points, slots, 6, [&](size_t first, std::span<Point> page) {
        for (size_t i = 0; i < page.size(); ++i) {
            const Vertex vertex(first + i);
            if (!dense && source.IsDeleted(vertex)) {
                continue;
            }

            /*
             * Retain the sign of untouched zeros and reject invalid projective
             * coordinates before they reach the low-level position setter.
             */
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
    if (!finite.load(std::memory_order_relaxed)) {
        return nullptr;
    }
    return candidate;
}

/**
 * @brief Replays an absolute drag on its original coordinates while protecting undo branches.
 * @param mesh Active mesh associated with this context.
 * @param version Last accepted version, advanced only after a valid edit.
 * @param changes Immutable start and target coordinates in their original slot order.
 * @param value Requested offset or normalized fraction.
 * @param current Last accepted parameter, unchanged on rejection.
 * @param evaluate Computes a point from a captured entry and the requested parameter.
 */
template <class Entry, class Evaluate>
void UpdateDrag(
    Mesh&                        mesh,
    std::shared_ptr<const Mesh>& version,
    const std::vector<Entry>&    changes,
    float                        value,
    float&                       current,
    const Evaluate&              evaluate) {
    if (!std::isfinite(value) || !version || !mesh.SharesStateWith(*version) ||
        Base::Equal(current, value)) {
        return;
    }
    auto candidate = mesh.MakeSnapshot();
    for (const auto& entry : changes) {
        const auto p = evaluate(entry, value);
        candidate->SetPosition(entry.vertex_, Point(p.x, p.y, p.z));
    }
    if (mesh.TryCommitPositions(*candidate)) {
        version = std::move(candidate);
        current = value;
    }
}

/**
 * @brief Interpolates stored targets after validating the original finite slider value.
 * @param mesh Context owner.
 * @param version Last successful version retained by the context.
 * @param changes Original and target points of affected vertices.
 * @param offset Requested fraction, clamped to the unit interval.
 * @param current Last successfully applied fraction.
 */
template <class Entry>
void UpdateFraction(
    Mesh&                        mesh,
    std::shared_ptr<const Mesh>& version,
    const std::vector<Entry>&    changes,
    float                        offset,
    float&                       current) {
    if (!std::isfinite(offset)) {
        return;
    }
    UpdateDrag(
        mesh,
        version,
        changes,
        std::clamp(offset, 0.0f, 1.0f),
        current,
        [](const Entry& entry, float t) { return entry.start_ * (1.0f - t) + entry.target_ * t; });
}

}

#endif
