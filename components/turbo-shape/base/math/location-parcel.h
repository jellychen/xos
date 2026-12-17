/**
 * @file location-parcel.h
 * @brief Location parcel for geometry primitives.
 */

#ifndef TS_BASE_MATH_LOCATION_PARCEL_H
#define TS_BASE_MATH_LOCATION_PARCEL_H

#include "base/require.h"
#include "location.h"

namespace XOS::TS::Math {

/**
 * @brief Location parcel for geometry.
 */
class LocationParcel {
public:

    /**
     * @brief Initializes the location parcel with its default state.
     */
    LocationParcel() = default;

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    LocationParcel* GetPtr() {
        return this;
    }

    /**
     * @brief Converts the stored components to a location.
     * @return Converted value with independent storage.
     */
    operator const Location() const {
        return location_;
    }

    /**
     * @brief Converts the stored components to a location.
     * @return Converted value with independent storage.
     */
    operator Location() {
        return location_;
    }

    /**
     * @brief Location.
     */
    Location location_;
};

}

#endif
