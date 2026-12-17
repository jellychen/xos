/**
 * @file subdivision.h
 * @brief Subdivision for polygon soup.
 */

#ifndef TS_SOUP_SUBDIVISION_SUBDIVISION_H
#define TS_SOUP_SUBDIVISION_SUBDIVISION_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "subdivision/subdivision-consecutiveness.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup subdivision for polygon soup.
 */
class SoupSubdivision final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup subdivision with its default state.
     */
    SoupSubdivision() = default;

    /**
     * @brief Computes the perform result for polygon soup.
     * @param soup Polygon soup borrowed for the operation.
     * @param result Destination for the result.
     * @param level Refinement or hierarchy level.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool Perform(Soup* soup, Soup* result, int level = 1);

    /**
     * @brief Refines geometry with explicitly supplied UVs instead of the stored channels.
     * @param soup Control mesh borrowed for the call.
     * @param result Destination, possibly the input, replaced only after success.
     * @param level Positive number of refinements.
     * @param uv Vertex and corner textures. An empty view requests geometry only.
     * @return True after all output buffers have been validated and published.
     */
    [[nodiscard]] static bool Perform(Soup* soup, Soup* result, int level, const SubdivisionUV& uv);
};

}

#endif
