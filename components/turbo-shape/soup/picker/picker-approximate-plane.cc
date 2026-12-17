/**
 * @file picker-approximate-plane.cc
 * @brief Picker approximate plane for polygon soup.
 */

#include "picker.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Fits a supporting plane to the supplied vertices.
 * @param offset Displacement or starting offset.
 * @param count Number of entries to process.
 * @return Approximate plane.
 */
XOS::TS::Math3D::Plane SoupPicker::ApproximatePlane(size_t offset, size_t count) const {
    auto center = CalcFaceCenter(offset, count);

    auto normal = CalcFaceNormal(offset, count);

    return XOS::TS::Math3D::Plane(normal, center);
}

}
