/**
 * @file render-quality.h
 * @brief Shared viewport and still-image sampling presets.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RENDER_QUALITY_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_RENDER_QUALITY_H
#include "app/sr3d/model/raster-settings.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/scene/light/directional.h"
#include "components/nerion/scene/light/point.h"
#include "components/nerion/scene/light/rect-area.h"
#include "components/nerion/scene/light/spot.h"
#include <algorithm>
#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Configure depth-based screen lighting in the same units as the model.
 * @param scene Active scene shared by the viewport and export.
 * @param high Use the depth-driven lighting pipeline.
 * @param span Current world-space frame span.
 * @param settings Independent raster preferences retained by the document.
 */
inline void SetRenderQuality(
    Nerion::Scene&        scene,
    bool                  high,
    float                 span     = 4.f,
    const RasterSettings& settings = {}) {
    scene.SetHighQualityRendering(high);
    scene.shadows_enabled_             = high || settings.shadows_;
    scene.shadow_map_size_             = high ? settings.shadow_size_ : 512;
    scene.environment_shadows_enabled_ = high;
    // Depth consumers force a single sample. Let the opaque high-quality view run FXAA.
    scene.SetMsaaSamples(high ? 1 : settings.msaa_);
    scene.ResetScreenSpaceLighting();
    if (!high) {
        return;
    }
    span                            = std::clamp(span, .01f, 1.e7f);
    auto indirect                   = *scene.ScreenSpaceIndirectLight();
    auto contact                    = *scene.ScreenSpaceAmbientOcclusion();
    auto reflection                 = *scene.ScreenSpaceReflections();
    indirect.sample_dense_emitters_ = true;
    indirect.max_distance_          = span * .75f;
    indirect.thickness_             = span * .015f;
    contact.radius_                 = span * .035f;
    contact.bias_                   = span * .0004f;
    reflection.max_distance_        = span * 1.5f;
    reflection.thickness_           = span * .01f;
    scene.SetScreenSpaceIndirectLight(settings.indirect_ ? std::optional{indirect} : std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(settings.contact_ ? std::optional{contact} : std::nullopt);
    scene.SetScreenSpaceReflections(
        settings.reflections_ ? std::optional{reflection} : std::nullopt);
}

/** @brief Match shadow frusta to the lamp's physical working distance in mm. */
inline void FitShadow(Nerion::Object3D& light, float distance) {
    light.cast_shadow_ = true;
    const auto range   = std::max(.01f, distance);
    const auto fit     = [range](Nerion::LightShadow& shadow) {
        shadow.near_plane_  = .005f * range;
        shadow.far_plane_   = 5.f * range;
        shadow.normal_bias_ = .0006f * range;
    };
    if (auto* sun = dynamic_cast<Nerion::DirectionalLight*>(&light)) {
        fit(sun->shadow_);
        sun->shadow_extent_       = range;
        sun->shadow_source_angle_ = .009f;
        sun->shadow_.radius_      = 6.f;
    } else if (auto* point = dynamic_cast<Nerion::PointLight*>(&light)) {
        fit(point->shadow_);
    } else if (auto* spot = dynamic_cast<Nerion::SpotLight*>(&light)) {
        fit(spot->shadow_);
    } else if (auto* panel = dynamic_cast<Nerion::RectAreaLight*>(&light)) {
        fit(panel->shadow_);
    }
}
}
#endif
