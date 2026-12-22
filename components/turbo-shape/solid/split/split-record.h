/**
 * @file split-record.h
 * @brief Retains the provenance of all faces and edges of an imprinted snapshot.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SPLIT_SPLIT_RECORD_H
#define TS_SOLID_SPLIT_SPLIT_RECORD_H

#include "face-parts.h"

namespace XOS::TS::Solid {

/**
 * @brief Maps an output face to one face of the sole input operand.
 */
struct FaceTrace {
    /**
     * @brief Original face number in the retained source.
     */
    std::size_t source_;

    /**
     * @brief True for every descendant of a divided face, false for a kept face.
     */
    bool split_;
};

/**
 * @brief Stores the checked result and its one-step history independently of the undo stack.
 */
class SplitRecord {
public:

    /**
     * @brief Original immutable operand and the new snapshot with per-selection ranges.
     */
    Body      source_;
    FaceParts result_;

    /**
     * @brief Input face numbers left intact, in the original request order.
     */
    std::vector<std::size_t> missed_;

    /**
     * @brief Source face and change for every output face, in output index order.
     */
    std::vector<FaceTrace> faces_;

    /**
     * @brief Source edge for each surviving fragment, absent for newly imprinted seams.
     */
    std::vector<std::optional<std::size_t>> edges_;
};

}

#endif
