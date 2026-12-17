/**
 * @file uv.h
 * @brief Uv for polygon soup.
 */

#ifndef TS_SOUP_PARAMETERIZATION_UV_H
#define TS_SOUP_PARAMETERIZATION_UV_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS {

class Soup;
class SoupStitchedEdges;

/**
 * @brief Generates texture coordinates for a borrowed polygon soup.
 */
class SoupUV final : public XOS::TS::Base::Nonheap, public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup UV from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupUV(Soup* soup = nullptr);

    /**
     * @brief Selects the polygon soup used by subsequent operations.
     * @param soup Polygon soup borrowed for the operation.
     */
    void SetSoup(Soup* soup);

    /**
     * @brief Discards the current contents.
     * @return True if the requested operation succeeds.
     */
    bool Clear();

    /**
     * @brief Retrieves the spherical of the soup UV.
     * @return True if the requested operation succeeds.
     */
    bool Spherical();

    /**
     * @brief Retrieves the cylindrical of the soup UV.
     * @return True if the requested operation succeeds.
     */
    bool Cylindrical();

    /**
     * @brief Retrieves the triplanar of the soup UV.
     * @return True if the requested operation succeeds.
     */
    bool Triplanar();

    /**
     * @brief Unwraps the soup into per-corner coordinates and commits only a complete solution.
     * @param edges Edges participating in the operation or null when omitted.
     * @return True if the requested operation succeeds.
     */
    bool Accurate(const SoupStitchedEdges* edges = nullptr);

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_ = nullptr;
};

}

#endif
