/**
 * @file css-color-parser.h
 * @brief Css color parser for geometry primitives.
 */

#ifndef TS_BASE_MATH_CSS_COLOR_PARSER_H
#define TS_BASE_MATH_CSS_COLOR_PARSER_H

#include "base/require.h"
#include "color.h"

namespace XOS::TS::Math {

/**
 * @brief Computes the css color parser result for geometry.
 * @param cssStr Css str.
 * @param color Color value.
 * @return True if the requested operation succeeds.
 */
bool CssColorParser(const char* cssStr, Color* color);

}

#endif
