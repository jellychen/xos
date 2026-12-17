/**
 * @file subdivision-simple-coplanar.h
 * @brief Subdivision simple coplanar for polygon soup.
 */

#ifndef TS_SOUP_SUBDIVISION_SUBDIVISION_SIMPLE_COPLANAR_H
#define TS_SOUP_SUBDIVISION_SUBDIVISION_SIMPLE_COPLANAR_H

#include "base/require.h"
#include "base/math/subdivision-uv.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup subdivision simple coplanar for polygon soup.
 */
class SoupSubdivisionSimpleCoplanar {
public:

    /**
     * @brief Performs the once.
     * @param soup Polygon soup borrowed for the operation.
     * @param result Destination for the result.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool PerformOnce(Soup* soup, Soup* result);

    /**
     * @brief Computes the perform result for polygon soup.
     * @param soup Polygon soup borrowed for the operation.
     * @param result Destination for the result.
     * @param level Refinement or hierarchy level.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool Perform(Soup* soup, Soup* result, int level);

    /**
     * @brief Preserves per-face UV seams through one or more linear quad splits.
     * @param soup Control mesh borrowed for the call.
     * @param result Destination, possibly the input, replaced only after success.
     * @param level Positive number of refinements.
     * @param uv Explicit controls replacing stored UVs. Empty requests geometry only.
     * @return True after all levels succeeded.
     */
    [[nodiscard]] static bool Perform(Soup* soup, Soup* result, int level, const SubdivisionUV& uv);

private:

    /**
     * @brief Builds a single geometric level for an unpublished working version.
     * @param soup Validated control mesh.
     * @param result Private geometry output.
     * @return True after populating the child topology.
     */
    static bool Split(Soup* soup, Soup* result);
};

}

#endif
