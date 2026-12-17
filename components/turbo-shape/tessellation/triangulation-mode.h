/**
 * @file triangulation-mode.h
 * @brief Separates unconditional corner emission from checked modeling conversions.
 */

#ifndef TS_TESSELLATION_TRIANGULATION_MODE_H
#define TS_TESSELLATION_TRIANGULATION_MODE_H

namespace XOS::TS {

/**
 * @brief Chooses how a triangulator treats geometrically ambiguous input.
 */
enum class TriangulationMode {
    /**
     * @brief Emit n-2 triangles per accessible polygon, retaining repeated and collinear corners.
     */
    DIRECT,

    /**
     * @brief Retain stricter per-face tests for conversions that cannot accept partial polygons.
     */
    CHECKED
};

}

#endif
