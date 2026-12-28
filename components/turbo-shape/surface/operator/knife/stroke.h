/**
 * @file stroke.h
 * @brief Project a logical pixel polyline onto a private surface branch.
 */
#ifndef TS_SURFACE_OPERATOR_KNIFE_STROKE_H
#define TS_SURFACE_OPERATOR_KNIFE_STROKE_H

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::TS::Surface {
class Mesh;

namespace KnifeOps {

/** @brief One immutable view and an ordered path in top-left logical pixels. */
struct Stroke {
    glm::dmat4 local_to_clip_{1};
    glm::vec2 viewport_{};
    std::vector<glm::vec2> points_;
    /** @brief Exact local contour, without the repeated closure vertex, for face placement. */
    std::vector<glm::vec3> surface_path_;
    glm::dvec3 projection_{};
    bool perspective_ = false;
    bool through_ = false;

    /** @brief Closed regular contour oriented by the center-to-rim vector. */
    [[nodiscard]] static std::vector<glm::vec2> Outline(glm::vec2 center, glm::vec2 rim, int sides);

    /** @brief Resolve a cursor to the nearest point on a projected edge or vertex. */
    [[nodiscard]] glm::vec2 Snap(glm::vec2 cursor, glm::vec3 a, glm::vec3 b, float radius) const;

    using Edges = std::vector<std::array<std::uint32_t, 2>>;

    /** @brief Return a checked copy, leaving the caller's mesh intact on a miss or rejection. */
    [[nodiscard]] std::shared_ptr<Mesh> Apply(const Mesh& source, std::size_t expected_faces,
                                              Edges* edges = nullptr) const;
};

}
}
#endif
