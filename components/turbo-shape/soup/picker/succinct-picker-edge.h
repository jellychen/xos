/**
 * @file succinct-picker-edge.h
 * @brief Succinct picker edge for polygon soup.
 */

#ifndef TS_SOUP_PICKER_SUCCINCT_PICKER_EDGE_H
#define TS_SOUP_PICKER_SUCCINCT_PICKER_EDGE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/spatial/ray.h"
#include "soup/edge.h"
#include "picker.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Succinct picker edge for polygon soup.
 */
class SuccinctPickerEdge final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the succinct picker edge from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SuccinctPickerEdge(Soup* soup);

    /**
     * @brief Tests the current selection query against the supplied geometry.
     * @param ray Query ray in model coordinates.
     * @param edge Edge to process.
     * @return True if a matching element was found.
     */
    bool Pick(const XOS::TS::Math3D::Ray& ray, SoupEdgeKey& edge);

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_;

    /**
     * @brief Picker.
     */
    SoupPicker picker_;
};

}

#endif
