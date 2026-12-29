/**
 * @file position-drag.h
 * @brief Replays fixed vertex tracks directly into the active COW position pages.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_POSITION_DRAG_H
#define TS_SURFACE_OPERATOR_DEFORMATION_POSITION_DRAG_H

#include "surface/mesh.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace XOS::TS::Surface::DeformationOps::Detail {

/**
 * @brief Stores layout and a weak identity only. The caller owns all history.
 * @details Tracks stay immutable until the next setup. Discard the tool on topology changes.
 */
class PositionDrag final {
public:

    /**
     * @brief Records whether all controls form one uninterrupted run of vertex slots.
     * @param mesh Active owner after the initial deformation.
     * @param tracks Original positions and absolute interpolation data.
     */
    template <class Track>
    void Bind(const Mesh& mesh, const std::vector<Track>& tracks) {
        owner_  = mesh.ObservePositions();
        slots_  = mesh.VerticesSize();
        live_   = mesh.VerticesCount();
        packed_ = slots_ == live_ && tracks.size() == slots_ && Packed(tracks, 0);
    }

    /**
     * @brief Checks the layout once when controls are created, including shell layers.
     * @param tracks Controls in the order recorded by the operator.
     * @param first Physical slot of the first vertex.
     * @return True for consecutive handles with bounded interpolation inputs.
     */
    template <class Track>
    [[nodiscard]] static bool Packed(const std::vector<Track>& tracks, size_t first) {
        for (const auto& track : tracks) {
            if (track.vertex_.Index() != first++ || !Bounded(track.start_)) {
                return false;
            }
            if constexpr (requires(const Track& t) { t.target_; }) {
                if (!Bounded(track.target_)) {
                    return false;
                }
            } else if constexpr (requires(const Track& t) { t.dir_; }) {
                if (!Bounded(track.dir_)) {
                    return false;
                }
            } else if constexpr (requires(const Track& t) { t.normal_; }) {
                if (!Bounded(track.normal_)) {
                    return false;
                }
            } else if (!(std::abs(track.weight_) <= limit_)) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Resolves each COW page once and streams the requested range in slot order.
     * @param mesh Active destination with unchanged topology.
     * @param tracks Consecutive controls verified at setup.
     * @param value Absolute parameter in the operator's units.
     * @param evaluate Pure map from an original track and parameter to its new position.
     */
    template <class Track, class Evaluate>
    static void
    Write(Mesh& mesh, const std::vector<Track>& tracks, float value, const Evaluate& evaluate) {
        size_t i = 0;
        while (i < tracks.size()) {
            const auto vertex = tracks[i].vertex_;
            const auto left   = kSegmentCellSize - vertex.Index() % kSegmentCellSize;
            const auto count  = std::min(tracks.size() - i, size_t(left));
            auto*      page   = &mesh.vpoint_(vertex);
            for (size_t j = 0; j < count; ++j) {
                const auto p = evaluate(tracks[i + j], value);
                page[j]      = Point(p.x, p.y, p.z);
            }
            i += count;
        }
    }

    /**
     * @brief Recomputes absolute coordinates without keeping the previous frame.
     * @param mesh Mesh used at setup.
     * @param tracks Immutable vertex controls.
     * @param value New absolute drag parameter.
     * @param current Last accepted parameter.
     * @param evaluate Computes an absolute point directly from one control.
     */
    template <class Track, class Evaluate>
    void Update(
        Mesh&                     mesh,
        const std::vector<Track>& tracks,
        float                     value,
        float&                    current,
        const Evaluate&           evaluate) {
        if (!std::isfinite(value) || tracks.empty() || Base::Equal(current, value) ||
            mesh.VerticesSize() != slots_ || mesh.VerticesCount() != live_ ||
            !mesh.OwnsPositions(owner_)) {
            return;
        }

        if (packed_ && std::abs(value) <= limit_) {
            Write(mesh, tracks, value, evaluate);
        } else {
            /*
             * Sparse controls can include unassigned slots. Resolve them and any
             * exceptional float range before publishing the first coordinate.
             */
            for (const auto& track : tracks) {
                if (!track.vertex_.IsValid()) {
                    continue;
                }
                const auto p = evaluate(track, value);
                if (!mesh.Available(track.vertex_) || !std::isfinite(p.x) || !std::isfinite(p.y) ||
                    !std::isfinite(p.z)) {
                    return;
                }
            }
            for (const auto& track : tracks) {
                if (track.vertex_.IsValid()) {
                    const auto p = evaluate(track, value);
                    mesh.SetPosition(track.vertex_, Point(p.x, p.y, p.z));
                }
            }
        }
        if (!mesh.OwnsPositions(owner_)) {
            owner_ = mesh.ObservePositions();
        }
        current = value;
    }

    /**
     * @brief Interpolates start and target coordinates in the original arithmetic order.
     * @param mesh Active surface.
     * @param tracks Original start and target pairs.
     * @param offset Requested fraction, clamped to the unit interval.
     * @param current Last accepted fraction.
     */
    template <class Track>
    void
    UpdateFraction(Mesh& mesh, const std::vector<Track>& tracks, float offset, float& current) {
        if (std::isfinite(offset)) {
            Update(
                mesh,
                tracks,
                std::clamp(offset, 0.f, 1.f),
                current,
                [](const Track& track, float t) {
                    return track.start_ * (1.f - t) + track.target_ * t;
                });
        }
    }

    /**
     * @brief Product of two bounded inputs fits in float with headroom for vector sums.
     */
    static constexpr float limit_ = 0x1p62f;

private:

    /**
     * @brief Tests a captured vector once before allowing unchecked interpolation.
     * @param p Position, direction or target.
     * @return True if every component is finite and bounded.
     */
    template <class Vector>
    [[nodiscard]] static bool Bounded(const Vector& p) {
        return std::abs(p.x) <= limit_ && std::abs(p.y) <= limit_ && std::abs(p.z) <= limit_;
    }

    /**
     * @brief Non-owning reference to the accepted coordinate column across COW writes.
     */
    std::weak_ptr<const void> owner_;

    /**
     * @brief Physical size, live count and eligibility for contiguous writes.
     */
    size_t slots_  = 0;
    size_t live_   = 0;
    bool   packed_ = false;
};

}

#endif
