/** @file vertex-travel.h
 * @brief Shared first-contact calculation for polygon cages and mesh bevels.
 */
#pragma once

#include <glm/vec3.hpp>
#include <cstddef>
#include <limits>
#include <map>
#include <span>
#include <vector>

namespace XOS::TS::Surface::Chamfer::V {

/** @brief Compute cut directions and available travel before any topology edits. */
class VertexTravel {
public:
    struct Ray {
        size_t id_;
        glm::vec3 delta_;
        bool shared_;
    };

    /** @brief Register one ordered fan. Append scaled unit rays for polygonal caps. */
    bool Include(size_t id, std::span<const Ray> fan, std::vector<glm::vec3>& directions);

    /** @brief Collect a face wedge from an indexed polygon cage. */
    void Corner(size_t id, Ray previous, Ray next);

    /** @brief Resolve the collected wedges without allocating a second mesh. */
    [[nodiscard]] float CageMaximum();

    [[nodiscard]] float Maximum() const;
    [[nodiscard]] float Collision() const { return limit_; }

private:
    float limit_ = std::numeric_limits<float>::infinity();
    std::map<std::pair<size_t, size_t>, float> rates_;
    std::map<size_t, std::map<size_t, std::pair<Ray, Ray>>> wedges_;
};
}
