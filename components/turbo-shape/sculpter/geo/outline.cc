/**
 * @file outline.cc
 * @brief Build a bounded gesture contour.
 */
#include "outline.h"
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Sculpter {
void MaskOutline::Extend(glm::vec2 point) {
    if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
        return;
    }
    if (shape_ != MaskShape::LASSO && points_.size() == 2) {
        points_.back() = point;
        return;
    }
    if (!points_.empty() && glm::distance(point, points_.back()) < 1.5f) {
        return;
    }
    if (points_.size() == 1024) {
        for (size_t i = 1; i < 512; ++i) {
            points_[i] = points_[2 * i];
        }
        points_.resize(512);
    }
    points_.push_back(point);
}

}
