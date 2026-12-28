/** @brief Lightweight membership query for the scene inspector and controller. */
#pragma once
#include <glm/mat4x4.hpp>
#include <optional>
#include <string_view>
#include <cstdint>

namespace XOS::Sr3d::Detail {
// Each member can be sampled on its own in object mode. Only its own
// rest vertices and weight rows are stored alongside the shared actions.
struct RigMember {
    uint64_t         group_ = 0;
    uint32_t         count_ = 0, ordinal_ = 0;
    glm::mat4        to_local_{1};
    std::string_view header_, rows_, tracks_;
    uint32_t         vertices_ = 0;
};

[[nodiscard]] std::optional<RigMember> RigMembership(std::string_view bytes);
}
