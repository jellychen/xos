/**
 * @file roll-prediction.h
 * @brief Represents a clipped trial step in a pair of fillet charts.
 */

#ifndef TS_SOLID_BLEND_ROLL_PREDICTION_H
#define TS_SOLID_BLEND_ROLL_PREDICTION_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Trial point after clipping both unit charts in surface order.
 */
struct RollPrediction {
    /**
     * @brief Coordinates on the larger and smaller cylinders.
     */
    glm::dvec2 first_, second_;

    /**
     * @brief Remaining distance along the tangent after clipping.
     */
    double step_;
};

}

#endif
