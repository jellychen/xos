/**
 * @file io-exception.h
 * @brief Reports io failures during surface operations.
 */

#ifndef TS_SURFACE_IO_EXCEPTION_H
#define TS_SURFACE_IO_EXCEPTION_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief IO exception for halfedge connectivity.
 */
class IOException : public std::runtime_error {
public:

    /**
     * @brief Initializes the IO exception from the supplied parameters.
     * @param what What.
     */
    IOException(const std::string& what) : std::runtime_error(what) {
    }
};
}

#endif
