/**
 * @file record-marks.h
 * @brief Geometric marks for matching STEP entities.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_RECORD_MARKS_H
#define TS_SOLID_IO_RECORD_MARKS_H

#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Reference samples in the original face and edge order.
 */
struct RecordMarks {
    /**
     * @brief Interior face samples and edge midpoints in model coordinates.
     */
    std::vector<glm::dvec3> faces_, edges_;
};
}

#endif
