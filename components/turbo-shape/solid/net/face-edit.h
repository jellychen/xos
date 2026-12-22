/**
 * @file face-edit.h
 * @brief Selects one tensor face and its target uniform space.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_FACE_EDIT_H
#define TS_SOLID_NET_FACE_EDIT_H

#include "control-net.h"

namespace XOS::TS::Solid {

/**
 * @brief One rebuild request on a face of the original record.
 */
struct FaceEdit {
    /**
     * @brief Zero-based face index.
     */
    std::size_t face_ = 0;

    /**
     * @brief Target degrees and positive uniform span counts in U and V.
     */
    std::array<unsigned, 2> degree_{3, 3};
    NetIndex                spans_{1, 1};
};

}

#endif
