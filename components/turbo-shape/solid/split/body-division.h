/**
 * @file body-division.h
 * @brief Records a solid division in source topology numbers.
 * @details Adapted from SolidCore split and history operations. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_BODY_DIVISION_H
#define TS_SOLID_SPLIT_BODY_DIVISION_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Identifies the retained half or an unchanged operand.
 */
enum class PieceSide {
    /**
     * @brief No new section separated material.
     */
    WHOLE,

    /**
     * @brief Opposite the tool normal.
     */
    BACK,

    /**
     * @brief Along the tool normal.
     */
    FRONT
};

/**
 * @brief Closed component with ancestry indexed by its own face and edge numbers.
 */
struct BodyPiece {
    /**
     * @brief Independent solid or the original snapshot on a miss.
     */
    Body body_;

    /**
     * @brief Membership in the ordered partition.
     */
    PieceSide side_ = PieceSide::WHOLE;

    /**
     * @brief Source face for each output face. A new section has no source.
     */
    std::vector<std::optional<std::size_t>> faces_;

    /**
     * @brief Source edge for each output edge. A new section curve has no source.
     */
    std::vector<std::optional<std::size_t>> edges_;
};

/**
 * @brief Holds one immutable operand and all components of its division.
 */
class BodyDivision {
public:

    /**
     * @brief Source of every inherited face and edge id.
     */
    Body source_;

    /**
     * @brief A single unchanged solid or the back components followed by the front components.
     */
    std::vector<BodyPiece> pieces_;

    /**
     * @brief Distinguishes a completed separation from a valid miss.
     * @return True when both halves contain closed material.
     */
    [[nodiscard]] bool Separated() const noexcept {
        return pieces_.size() > 1;
    }
};

}

#endif
