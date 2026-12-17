/**
 * @file invalid-input-exception.h
 * @brief Reports invalid input failures during surface operations.
 */

#ifndef TS_SURFACE_INVALID_INPUT_EXCEPTION_H
#define TS_SURFACE_INVALID_INPUT_EXCEPTION_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Invalid input exception for halfedge connectivity.
 */
class InvalidInputException : public std::invalid_argument {
public:

    /**
     * @brief Initializes the invalid input exception from the supplied parameters.
     * @param what What.
     */
    InvalidInputException(const std::string& what) : std::invalid_argument(what) {
    }
};
}

#endif
