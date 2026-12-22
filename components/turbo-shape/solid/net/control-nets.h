/**
 * @file control-nets.h
 * @brief Reads exact face control nets and diagnoses spacing and knot redundancy.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_CONTROL_NETS_H
#define TS_SOLID_NET_CONTROL_NETS_H

#include "edit-limits.h"
#include "face-edit.h"
#include "net-check.h"
#include "net-edited.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Read-only control net operations on a body snapshot or a standalone patch.
 */
class ControlNets {
public:

    /**
     * @brief Default record budget shared with the face control net API.
     */
    static constexpr std::size_t kMaxPoints = 1U << 16;

    /**
     * @brief Reads a standalone tensor surface.
     * @param surface Source support.
     * @param maxPoints Maximum number of controls allowed before allocating.
     * @param coincident Distance for coincident points in model units.
     * @return Owned net with the read status.
     */
    [[nodiscard]] static ControlNet
    Read(const Surface& surface, std::size_t maxPoints = kMaxPoints, double coincident = 1.e-7);

    /**
     * @brief Reads an exact face and records orientation and trim restrictions.
     * @param body Source snapshot.
     * @param face Zero-based face index.
     * @param maxPoints Maximum number of controls allowed before allocating.
     * @param coincident Distance for coincident points in model units.
     * @return Owned net with the read status.
     */
    [[nodiscard]] static ControlNet FaceNet(
        const Body& body,
        std::size_t face,
        std::size_t maxPoints  = kMaxPoints,
        double      coincident = 1.e-7);

    /**
     * @brief Checks a tensor surface without constructing a shell.
     * @param surface Source support.
     * @param tolerance Positive deviation limit for removing knots.
     * @param maxPoints Maximum number of controls allowed before allocating.
     * @param coincident Distance for coincident points in model units.
     * @return Original net with findings or the read failure.
     */
    [[nodiscard]] static NetCheck Check(
        const Surface& surface,
        double         tolerance,
        std::size_t    maxPoints  = kMaxPoints,
        double         coincident = 1.e-7);

    /**
     * @brief Checks one exact face of a retained snapshot.
     * @param body Source snapshot.
     * @param face Zero-based face index.
     * @param tolerance Positive deviation limit for removing knots.
     * @param maxPoints Maximum number of controls allowed before allocating.
     * @param coincident Distance for coincident points in model units.
     * @return Original net with findings or the read failure.
     */
    [[nodiscard]] static NetCheck CheckNet(
        const Body& body,
        std::size_t face,
        double      tolerance,
        std::size_t maxPoints  = kMaxPoints,
        double      coincident = 1.e-7);

    /**
     * @brief Rebuilds selected tensor faces in one transaction, preserving boundary numbering.
     * @param body Immutable input snapshot.
     * @param edits Unique face indices with requested degrees and spans.
     * @param limits Positive movement tolerance and continuity policy.
     * @return Verified body with ordered reports or a diagnostic without a candidate.
     */
    [[nodiscard]] static NetEdited
    EditNets(const Body& body, std::span<const FaceEdit> edits, EditLimits limits);
};

}

#endif
