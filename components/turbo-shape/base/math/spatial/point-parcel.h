/**
 * @file point-parcel.h
 * @brief Point parcel for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_POINT_PARCEL_H
#define TS_BASE_MATH_SPATIAL_POINT_PARCEL_H

#include "base/require.h"
#include "point.h"

namespace XOS::TS::Math3D {

/**
 * @brief Point parcel for geometry.
 */
class PointParcel {
public:

    /**
     * @brief Initializes the point parcel with its default state.
     */
    PointParcel() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    PointParcel* GetPtr() {
        return this;
    }

    /**
     * @brief Converts the stored components to a point.
     * @return Converted value with independent storage.
     */
    operator const Point() const {
        return point_;
    }

    /**
     * @brief Converts the stored components to a point.
     * @return Converted value with independent storage.
     */
    operator Point() const {
        return point_;
    }

    /**
     * @brief Point.
     */
    Point point_;
};

}

#endif
