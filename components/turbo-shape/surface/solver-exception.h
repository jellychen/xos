/**
 * @file solver-exception.h
 * @brief Reports solver failures during surface operations.
 */

#ifndef TS_SURFACE_SOLVER_EXCEPTION_H
#define TS_SURFACE_SOLVER_EXCEPTION_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Solver exception for halfedge connectivity.
 */
class SolverException : public std::runtime_error {
public:

    /**
     * @brief Initializes the solver exception from the supplied parameters.
     * @param what What.
     */
    SolverException(const std::string& what) : std::runtime_error(what) {
    }
};
}

#endif
