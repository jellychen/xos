/**
 * @file ir-source-location.h
 * @brief Preserves logical source filenames, source indices, lines and columns.
 */

#ifndef GLSL_IR_SOURCE_LOCATION_H
#define GLSL_IR_SOURCE_LOCATION_H

#include <string>

namespace GLSL {

/**
 * @brief Logical coordinates, including filename presence separately from an empty filename.
 */
struct IrSourceLocation {
    /**
     * @brief Borrowed filename; null means string_ identifies the source.
     */
    std::string* name_ = nullptr;

    /**
     * @brief Logical source-string number, including negative internal preamble indices.
     */
    int string_ = 0;

    /**
     * @brief Logical line number, including zero or remapped #line values.
     */
    int line_ = 0;

    /**
     * @brief Logical source column tracked by the frontend.
     */
    int column_ = 0;
};

}  // namespace GLSL

#endif
