/**
 * @file subdivision-input.h
 * @brief Adapts packed and padded Soup domains for polygon subdivision.
 */

#ifndef TS_SOUP_SUBDIVISION_SUBDIVISION_INPUT_H
#define TS_SOUP_SUBDIVISION_SUBDIVISION_INPUT_H

#include "base/math/subdivision-uv.h"
#include "soup/soup.h"

#include <vector>

namespace XOS::TS::Detail {

/**
 * @brief Borrows tightly packed controls and materializes only ranges that contain padding.
 */
class SubdivisionInput final {
public:

    /**
     * @brief Validates the face layout and borrows the caller's data until refinement ends.
     * @param source Control cage retained by the caller.
     * @param uv Stored or explicitly supplied texture coordinates.
     * @param level Positive number of successive quad refinements.
     * @return False on invalid layout, attributes or child index overflow.
     */
    [[nodiscard]] bool Build(const Soup& source, const SubdivisionUV& uv, int level);

    /**
     * @brief Transfers texture coordinates using the coplanar operator's quad winding.
     * @param source Original control mesh.
     * @param child Private child whose geometry has already been populated.
     */
    void TransferCoplanar(const Soup& source, Soup& child) const;

    /**
     * @brief Packed controls valid for the lifetime of the adapter and the input data.
     */
    std::span<const uint32_t> indices_;
    SubdivisionUV             uv_;

private:

    /**
     * @brief Scratch owned only when source face ranges have gaps.
     */
    std::vector<uint32_t>  indices_buffer_;
    std::vector<glm::vec2> corners_buffer_;
};

}

#endif
