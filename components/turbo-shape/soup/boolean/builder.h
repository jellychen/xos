/**
 * @file builder.h
 * @brief Builder for polygon soup.
 */

#ifndef TS_SOUP_BOOLEAN_BUILDER_H
#define TS_SOUP_BOOLEAN_BUILDER_H

#include "base/require.h"

namespace XOS::TS {

class CsgPolygon;
class Soup;

/**
 * @brief Soup boolean builder for polygon soup.
 */
class SoupBooleanBuilder final {
public:

    /**
     * @brief Builds the polygon representation used by the boolean evaluator.
     * @param soup Polygon soup borrowed for the operation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<CsgPolygon> ToCsgPolygon(const Soup* soup);

    /**
     * @brief Builds the soup.
     * @param polygon Polygon boundary.
     * @param soup Polygon soup borrowed for the operation.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool BuildSoup(const CsgPolygon* polygon, Soup* soup);
};

}

#endif
