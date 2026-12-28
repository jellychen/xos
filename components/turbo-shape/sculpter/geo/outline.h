/**
 * @file outline.h
 * @brief Compact normalized contours for box, ellipse and lasso masks.
 */
#ifndef TS_SCULPTER_GEO_OUTLINE_H
#define TS_SCULPTER_GEO_OUTLINE_H

#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Sculpter {

enum class MaskShape {
    BRUSH,
    BOX,
    ELLIPSE,
    LASSO
};

/** @brief Keep the visible contour and the worker selection identical. */
struct MaskOutline {
    MaskShape              shape_    = MaskShape::BRUSH;
    bool                   subtract_ = false;
    std::vector<glm::vec2> points_;
    void                   Extend(glm::vec2 point);
};
}
#endif
