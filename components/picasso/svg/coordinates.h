/**
 * @file coordinates.h
 * @brief SVG coordinate attributes and viewport mappings.
 */

#ifndef XOS_PICASSO_SVG_COORDINATES_H
#define XOS_PICASSO_SVG_COORDINATES_H

#include "../geometry/affine.h"
#include "../geometry/rect.h"

#include <string_view>

namespace XOS::Picasso::Detail {

/**
 * @brief Resolves a supported CSS length into user units.
 * @param source Numeric length with an optional absolute unit or percent sign.
 * @param reference User units corresponding to 100 percent.
 * @return Length in user units.
 */
[[nodiscard]] double ReadSvgLength(std::string_view source, double reference);

/**
 * @brief Parses a four-number SVG viewBox.
 * @param source ViewBox attribute.
 * @return Origin and nonnegative dimensions.
 */
[[nodiscard]] Rect ReadSvgViewBox(std::string_view source);

/**
 * @brief Parses an SVG transform list in SVG multiplication order.
 * @param source Transform attribute.
 * @return Mapping from element to parent coordinates.
 */
[[nodiscard]] Affine ReadSvgTransform(std::string_view source);

/**
 * @brief Maps a viewBox to a viewport according to preserveAspectRatio.
 * @param box Positive-sized input viewBox.
 * @param viewport Positive-sized output rectangle.
 * @param aspect Aspect ratio attribute; an empty string uses xMidYMid meet.
 * @return Mapping from viewBox units into the viewport.
 */
[[nodiscard]] Affine FitSvgViewport(Rect box, Rect viewport, std::string_view aspect);

}

#endif
