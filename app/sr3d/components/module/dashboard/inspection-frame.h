/**
 * @file inspection-frame.h
 * @brief Bound nearby context for a temporary inspection camera.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_INSPECTION_FRAME_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_INSPECTION_FRAME_H

#include <algorithm>
#include <array>
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Give small defects context without shrinking a large opening to a thumbnail.
 * @param site World bounds of one verified finding.
 * @param model Selected mesh bounds at the current transform, when available.
 * @return Padded world bounds for the normal perspective or orthographic camera fit.
 */
[[nodiscard]] inline std::array<std::array<float, 3>, 2> InspectionFrame(
    std::array<std::array<float, 3>, 2>                      site,
    const std::optional<std::array<std::array<float, 3>, 2>>& model) noexcept {
    float feature = 0;
    float extent  = 0;
    for (int i = 0; i < 3; ++i) {
        feature = std::max(feature, site[1][i] - site[0][i]);
        if (model) {
            extent = std::max(extent, (*model)[1][i] - (*model)[0][i]);
        }
    }

    /*
     * The camera fit already reserves room for the docks. Limit extra context to
     * four percent of the model per side and keep a neighborhood around a vertex.
     * An isolated point without model bounds falls through to the camera point fit.
     */
    const float margin = extent > 0 ? std::clamp(.35f * feature, .012f * extent, .04f * extent)
                                    : .04f * feature;
    for (int i = 0; i < 3; ++i) {
        site[0][i] -= margin;
        site[1][i] += margin;
    }
    return site;
}

}
#endif
