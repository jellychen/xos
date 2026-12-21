/**
 * @file cell-pattern.h
 * @brief Linked outputs of one Voronoi texture evaluation.
 */

#ifndef NXR_RENDER_BACKEND_NATIVE_CELL_PATTERN_H
#define NXR_RENDER_BACKEND_NATIVE_CELL_PATTERN_H

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

struct Inputs;

/**
 * @brief Keep nearest-site information together until all dependent sockets are read.
 */
struct VoronoiSample {
    /**
     * @brief Site in original coordinate units. One-dimensional fields use only W.
     */
    glm::vec4 position_{};

    /**
     * @brief Cell color, optionally blended across neighbors and octaves.
     */
    glm::vec3 color_{};

    /**
     * @brief Active scalar, either a distance or the inscribed sphere radius.
     */
    float distance_{};
};

/**
 * @brief Evaluate the selected cellular feature in one to four dimensions.
 * @param inputs Linked node arguments and immutable settings.
 * @param point Unscaled spatial input before adding the W component.
 * @return Scalar, color and position signals for the active feature.
 * @throws std::domain_error For nonfinite coordinates or an unresolved input.
 */
[[nodiscard]] VoronoiSample CellPattern(const Inputs& inputs, glm::vec3 point);

}  // namespace XOS::Nerion::Detail

#endif
