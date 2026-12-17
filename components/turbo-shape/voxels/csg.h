/**
 * @file csg.h
 * @brief Csg for volume modeling.
 */

#ifndef TS_VOXELS_CSG_H
#define TS_VOXELS_CSG_H

#include "base/require.h"
#include "voxels.h"

namespace XOS::TS {

/**
 * @brief Voxels CSG boolean for level sets.
 */
class VoxelsCSGBoolean {
public:

    /**
     * @brief Computes the occupied region covered by either operand.
     * @param a First operand.
     * @param b Second operand.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    static bool Union(Voxels* a, Voxels* b, Voxels* result);

    /**
     * @brief Computes the common region of the two inputs.
     * @param a First operand.
     * @param b Second operand.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    static bool Intersection(Voxels* a, Voxels* b, Voxels* result);

    /**
     * @brief Subtracts the occupied region of the second input from the first.
     * @param a First operand.
     * @param b Second operand.
     * @param result Destination for the result.
     * @return True if the requested operation succeeds.
     */
    static bool Difference(Voxels* a, Voxels* b, Voxels* result);

private:

    /**
     * @brief Combines the two inputs into a single result.
     * @param a First operand.
     * @param b Second operand.
     * @param result Destination for the result.
     * @param intersection Flag controlling intersection.
     * @param difference Flag controlling difference.
     * @return True if the requested operation succeeds.
     */
    static bool Combine(Voxels* a, Voxels* b, Voxels* result, bool intersection, bool difference);
};

}

#endif
