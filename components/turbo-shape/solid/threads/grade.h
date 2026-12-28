/**
 * @file grade.h
 * @brief Identifies a tolerance class by name and side.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_GRADE_H
#define TS_SOLID_THREADS_GRADE_H

#include "size.h"

namespace XOS::TS::Solid::Threads {

/**
 * @brief A case-sensitive class selector. Returned labels have static storage.
 */
struct Grade {
    /**
     * @brief Borrowed class label such as 6H or 2A. Keep the source alive for the query.
     */
    std::string_view name_;
    /**
     * @brief Shaft or bore to which the designation applies.
     */
    Side side_;
    /**
     * @brief Compares both the label and side.
     * @param other Class to compare.
     * @return True for identical grade selectors.
     */
    bool operator==(const Grade& other) const noexcept = default;
};

}

#endif
