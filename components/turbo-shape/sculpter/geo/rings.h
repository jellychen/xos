/**
 * @file rings.h
 * @brief Compact ordered face corners and vertex incidence for sculpt snapshots.
 */
#ifndef TS_SCULPTER_GEO_RINGS_H
#define TS_SCULPTER_GEO_RINGS_H

#include "stencil.h"
#include "surface/face.h"
#include "surface/vertex.h"
#include <ranges>
#include <span>
#include <vector>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Immutable connectivity shared between spatial versions of the same topology.
 * @details A fan item addresses a polygon and the corner following its central vertex.
 * An open fan starts with an invalid face and the outgoing boundary neighbor's slot.
 */
struct Rings {
    using Face   = Surface::Face;
    using Vertex = Surface::Vertex;
    using Index  = Surface::IndexType;
    using Corner = std::pair<Face, Index>;

    std::vector<Index>   faces_;
    std::vector<Vertex>  corners_;
    std::vector<Index>   offsets_;
    std::vector<Corner>  fans_;
    std::vector<uint8_t> deleted_;
    size_t               live_ = 0;

    /**
     * @brief Shared regular neighborhoods, empty when no complete run matches.
     */
    std::vector<Stencil> stencils_;

    /**
     * @brief Certify ordered fans after packing and before publishing this topology.
     * @throws std::bad_alloc If the temporary run table cannot be allocated.
     */
    void BuildStencils();

    /**
     * @brief Look up a reusable triangle fan without touching polygon indices.
     * @param vertex Live vertex slot in this topology.
     * @return Borrowed run entry, or null for an irregular or partial run.
     */
    [[nodiscard]] const Stencil* FindStencil(Vertex vertex) const noexcept {
        const auto run = vertex.Index() / Stencil::kRun;
        if (run >= stencils_.size() || !stencils_[run].neighbors_[0].IsValid()) {
            return nullptr;
        }
        return &stencils_[run];
    }

    /** @brief Ordered polygon corners, including the original first corner. */
    [[nodiscard]] std::span<const Vertex> Vertices(Face face) const {
        const auto id = face.Index();
        return std::span(corners_).subspan(faces_[id], faces_[id + 1] - faces_[id]);
    }

    /** @brief The entire ordered fan is a contiguous slice. */
    [[nodiscard]] std::span<const Corner> Fan(Vertex vertex) const {
        const auto id = vertex.Index();
        return std::span(fans_).subspan(offsets_[id], offsets_[id + 1] - offsets_[id]);
    }

    /** @brief Outgoing edge destination, also valid for the open side of a rim. */
    [[nodiscard]] Vertex ToVertex(Corner c) const {
        return c.first.IsValid() ? corners_[c.second] : Vertex(c.second);
    }

    /** @brief Return the next corner of the same polygon. */
    [[nodiscard]] Corner Next(Corner c) const {
        const auto id = c.first.Index();
        return {c.first, c.second + 1 == faces_[id + 1] ? faces_[id] : c.second + 1};
    }

    /** @brief Return the previous corner of the same polygon. */
    [[nodiscard]] Corner Prev(Corner c) const {
        const auto id = c.first.Index();
        return {c.first, c.second == faces_[id] ? faces_[id + 1] - 1 : c.second - 1};
    }

    /** @brief Open fans start with the two rim neighbors, in traversal order. */
    [[nodiscard]] bool IsBoundary(Vertex v) const {
        const auto fan = Fan(v);
        return fan.empty() || !fan.front().first.IsValid();
    }

    /** @brief Test whether a corner of an open fan points along the rim. */
    [[nodiscard]] bool RimEdge(Vertex v, Corner c) const {
        const auto fan = Fan(v);
        return !c.first.IsValid() || (fan.size() > 1 && c == fan[1]);
    }
};
}
#endif
