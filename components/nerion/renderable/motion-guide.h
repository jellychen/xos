/** @file motion-guide.h
 * @brief Read-only bone samples in object space, shared with the viewport.
 */
#pragma once
#include <glm/vec3.hpp>
#include <memory>
#include <vector>

namespace XOS::Nerion {
struct MotionGuide {
    struct Sample {
        glm::vec3 tip_;
        int       time_;
        bool      key_;
    };

    struct Segment {
        glm::vec3 head_, tail_;
        bool      active_;
    };

    int                  time_ = 0;
    std::vector<Sample>  path_;
    std::vector<Segment> past_, future_;
};
}
