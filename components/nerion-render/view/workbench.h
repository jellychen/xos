/**
 * @file workbench.h
 * @brief Lighting and geometry inspection independent of authored mesh materials.
 */

#ifndef NXR_NERION_RENDER_VIEW_WORKBENCH_H
#define NXR_NERION_RENDER_VIEW_WORKBENCH_H

#include <memory>

namespace XOS::Nerion {

class MeshMaterial;

/**
 * @brief Choose the geometry attribute displayed in workbench mode.
 */
enum class WorkbenchStyle {
    /**
     * @brief A neutral clay capture lit from three camera-relative directions.
     */
    STUDIO,

    /**
     * @brief Encode view-space normals as RGB.
     */
    NORMAL,

    /**
     * @brief Draw the edges of every triangle.
     */
    WIREFRAME
};

namespace Detail {

/**
 * @brief Share the selected inspection material between viewport submissions.
 * @param style Display option selected by the application.
 * @return Immutable override for a single view.
 * @throws std::invalid_argument For an unknown style.
 */
[[nodiscard]] std::shared_ptr<const MeshMaterial> WorkbenchMaterial(WorkbenchStyle style);

}  // namespace Detail
}  // namespace XOS::Nerion

#endif
