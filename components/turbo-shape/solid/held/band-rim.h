/**
 * @file band-rim.h
 * @brief Keeps oriented lip edges in the same order as their sketch offsets.
 * @details Adapted from SolidCraft feature-plastic. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_BAND_RIM_H
#define TS_SOLID_HELD_BAND_RIM_H

#include "solid/query/body-query.h"
#include "solid/sketch/proximity.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One oriented cycle with explicit identities for arcs sharing both endpoints.
 */
struct BandRim {
    /**
     * @brief Start vertices and outgoing edge identities in traversal order.
     */
    std::vector<std::uint32_t> vertices_, edges_;

    /**
     * @brief Projects a face boundary in its outward frame, preserving arc direction.
     * @param shell Input incidence and curves.
     * @param query Shared source index.
     * @param frame Outward plane of the selected face.
     * @return Exact line and circle segments or no value for an unsupported trim.
     */
    [[nodiscard]] std::optional<std::vector<SketchSegment>>
    Profile(const Boundary& shell, const BodyQuery& query, const PlaneForm& frame) const;

    /**
     * @brief Offsets the directed ring, re-cutting adjacent arcs at sharp corners.
     * @param input Ordered line and arc segments.
     * @param width Distance to the left.
     * @param tolerance Model contact threshold.
     * @return Simple loop with matching segment indices or no value.
     */
    [[nodiscard]] static std::optional<std::vector<SketchSegment>>
    Inset(std::span<const SketchSegment> input, double width, double tolerance);

    /**
     * @brief Reads a complete loop into the candidate edge namespace.
     * @param shell Inspected input shell.
     * @param loop Cycle to retain.
     * @return Original vertices and one-based edge identities.
     */
    [[nodiscard]] static BandRim Read(const Boundary& shell, const Loop& loop);

    /**
     * @brief Appends one cycle, reversing both edge directions and vertex order if needed.
     * @param face Receiving cap.
     * @param reverse Traverse the rim backwards from its first corner.
     */
    void Append(TrimmedFace& face, bool reverse = false) const;
};

}

#endif
