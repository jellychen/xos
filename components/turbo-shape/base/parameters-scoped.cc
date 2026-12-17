/**
 * @file parameters-scoped.cc
 * @brief Parameters scoped for geometry primitives.
 */

#include "parameters-scoped.h"

namespace XOS::TS {

/**
 * @brief Retrieves the default of the parameters scoped.
 * @return Borrowed pointer to the default, valid while its owner retains the storage.
 */
ParametersScoped* ParametersScoped::Default() {
    static ParametersScoped instance;
    return &instance;
}

}
