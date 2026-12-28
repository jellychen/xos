/**
 * @file cage.h
 * @brief Compact indexed polygons separate from the tessellated display mesh.
 */
#ifndef APP_SR3D_MODEL_CAGE_H
#define APP_SR3D_MODEL_CAGE_H

#include <glm/vec3.hpp>
#include <span>
#include <memory>
#include <vector>
#include <cstdint>

namespace XOS::TS::Surface {
class Mesh;
}

namespace XOS::Sr3d::Detail {

/**
 * @brief Compact indexed polygons separate from the tessellated display mesh.
 */
struct Cage {
    std::vector<glm::vec3>     points_;
    std::vector<std::uint32_t> corners_;
    std::vector<std::uint32_t> offsets_{0};
    /** @brief Attribute source in the exact same vertex and face order as these polygons. */
    std::shared_ptr<const TS::Surface::Mesh> channels_;

    /** @brief Shared sample for face dots, through clicks and marquee visibility. */
    [[nodiscard]] glm::vec3 FaceCenter(std::size_t i) const {
        const auto ring = Face(i);
        glm::vec3  center(0);
        for (auto vertex : ring) {
            center += points_[vertex];
        }
        return center / static_cast<float>(ring.size());
    }

    /**
     * @brief Borrow a polygon ring until the next edit.
     * @param i Zero-based polygon number.
     * @return Vertex ids in perimeter order.
     */
    [[nodiscard]] std::span<const std::uint32_t> Face(std::size_t i) const {
        return {corners_.data() + offsets_[i], offsets_[i + 1] - offsets_[i]};
    }
};

}
#endif
