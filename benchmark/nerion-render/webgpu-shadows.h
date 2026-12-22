/**
 * @file webgpu-shadows.h
 * @brief Exercise persistent WebGPU light maps with identical browser and Dawn scenes.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_WEBGPU_SHADOWS_H
#define NXR_BENCHMARK_NERION_RENDER_WEBGPU_SHADOWS_H

#include "../../components/nerion-render/render.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <span>

namespace XOS::Nerion::Test {

/**
 * @brief Probe the red channel under an offscreen caster and at an unobstructed control.
 * @param target Warm WebGPU renderer temporarily using a 32 by 32 linear target.
 * @param read Submit a scene and return red bytes at the center and right edge.
 * @return True if projection, per-light filtering and atlas reuse all agree.
 * @throws std::exception For an invalid scene or failed GPU submission.
 */
inline bool CheckWebGpuShadows(WebGpuRenderer& target, const auto& read) {
    /*
     * A light at (3,0,4) projects a caster at (1.5,0,2) onto the origin.
     * Neither the caster nor any camera overlay covers the two probes.
     */
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 12.f};
    camera.position_.Set(0, 0, 4);
    ShaderGraph graph;
    const auto  tint = graph.ToonNode({0.8f, 0.4f, 0.2f});
    const auto  receiver =
        scene.CreateChild<Mesh>(std::make_shared<PlaneGeometry>(2, 2), graph.Compile(tint));
    receiver->receive_shadow_ = true;
    const auto plane          = std::make_shared<PlaneGeometry>(0.625f, 0.625f);
    const auto original       = graph.Diffuse({1, 1, 1});
    const auto blocker        = scene.CreateChild<Mesh>(plane, original);
    blocker->position_.Set(1.5f, 0, 2);
    blocker->cast_shadow_ = true;
    const auto key        = scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 3.f);
    key->position_.Set(3, 0, 4);
    key->cast_shadow_       = true;
    key->shadow_extent_     = 3;
    key->shadow_.far_plane_ = 12;
    key->shadow_.radius_    = 0;
    target.SetSize(32, 32);
    target.UseLinearOutput();

    /*
     * Compare against the linear Lambertian response. Count depth writes
     * from the first shadowed draw, including all cache invalidations.
     */
    const auto initial = target.ShadowPassCount();
    const auto probe   = [&](const char* label, int center, int right, unsigned passes) {
        const auto values = read(scene, camera);
        const auto writes = target.ShadowPassCount() - initial;
        if (std::abs(values[0] - center) > 2 || std::abs(values[1] - right) > 2 ||
            writes != passes) {
            std::fprintf(
                stderr,
                "WebGPU shadow failed %s, red %d/%d expected %d/%d, depth %llu/%u\n",
                label,
                values[0],
                values[1],
                center,
                right,
                static_cast<unsigned long long>(writes),
                passes);
            return false;
        }
        return true;
    };
    constexpr int kLit = 156;
    if (!probe("offscreen", 0, kLit, 1) || !probe("reuse", 0, kLit, 1)) {
        return false;
    }
    key->shadow_.intensity_   = 0.5f;
    key->shadow_.radius_      = 2.f;
    key->shadow_source_angle_ = 0.015f;
    if (!probe("strength", kLit / 2, kLit, 1)) {
        return false;
    }

    /*
     * A graph replacement changes the response stream. Neither change
     * invalidates the rigid depth map. Moving the caster must invalidate it.
     */
    key->shadow_.intensity_   = 1;
    key->shadow_source_angle_ = 0;
    graph.Set(tint, "color", Color{0.4f, 0.2f, 0.1f});
    const auto extra = graph.DiffuseNode({0.4f, 0.2f, 0.1f});
    receiver->SetMaterial(graph.Compile(graph.MixShader(tint, extra, 0.5f)));
    if (!probe("graph", 0, kLit / 2, 1)) {
        return false;
    }
    graph.Set(tint, "color", Color{0.8f, 0.4f, 0.2f});
    receiver->SetMaterial(graph.Compile(tint));
    blocker->position_.x_ += 0.625f;
    if (!probe("translation", kLit, 0, 2)) {
        return false;
    }
    key->position_.Set(0, 0, 4);
    if (!probe("light", 195, 195, 3)) {
        return false;
    }
    key->position_.Set(3, 0, 4);
    blocker->position_.x_  = 1.5f;
    scene.shadow_map_size_ = 512;
    if (!probe("resize", 0, kLit, 4)) {
        return false;
    }

    /*
     * Flipping the mesh transform should preserve its authored front.
     * A coverage map and clipping planes affect only the light silhouette.
     */
    MeshStandardMaterial mask;
    mask.shadow_side_  = MaterialSide::FRONT;
    blocker->scale_.x_ = -1;
    blocker->SetMaterial(mask);
    if (!probe("mirrored", 0, kLit, 5)) {
        return false;
    }
    mask.shadow_side_ = MaterialSide::BACK;
    blocker->SetMaterial(mask);
    if (!probe("back face", kLit, kLit, 6)) {
        return false;
    }
    mask.shadow_side_ = MaterialSide::DOUBLE;
    mask.alpha_test_  = 0.5f;
    mask.alpha_map_   = std::make_shared<Texture>(
        Image{
              {1, 1},
              {255, 0, 255, 255}
    },
        TextureColorSpace::LINEAR);
    blocker->SetMaterial(mask);
    if (!probe("cutout", kLit, kLit, 7)) {
        return false;
    }
    mask.alpha_map_.reset();
    mask.alpha_test_              = 0;
    scene.local_clipping_enabled_ = true;
    mask.clipping_.clip_shadows_  = true;
    const std::array planes{
        ClippingPlane{{1, 0, 0}, -2},
        ClippingPlane{{0, 0, 1},  0}
    };
    mask.clipping_.SetPlanes(planes);
    blocker->SetMaterial(mask);
    if (!probe("clip", kLit, kLit, 8)) {
        return false;
    }
    mask.clipping_.clip_intersection_ = true;
    blocker->SetMaterial(mask);
    if (!probe("intersection", 0, kLit, 9)) {
        return false;
    }
    blocker->SetMaterial(original);
    blocker->scale_.x_            = 1;
    scene.local_clipping_enabled_ = false;

    /*
     * Animated silhouettes must never hit the rigid caster cache.
     */
    MorphTarget slide;
    slide.relative_ = true;
    slide.positions_.assign(4, Vec3{0.625f, 0, 0});
    blocker->SetMorphTargets(std::span{&slide, 1});
    blocker->SetMorphWeight(0, 1);
    if (!probe("morph", kLit, 0, 10)) {
        return false;
    }
    blocker->SetGeometry(plane);
    receiver->receive_shadow_ = false;
    if (!probe("receiver off", kLit, kLit, 10)) {
        return false;
    }
    receiver->receive_shadow_ = true;
    blocker->cast_shadow_     = false;
    if (!probe("caster off", kLit, kLit, 10)) {
        return false;
    }
    blocker->cast_shadow_  = true;
    scene.shadows_enabled_ = false;
    if (!probe("disabled", kLit, kLit, 10)) {
        return false;
    }
    scene.shadows_enabled_ = true;
    key->visible_          = false;

    /*
     * Each local projection sees the same center ray. The right probe is
     * farther from the light axis but remains inside the spot cone.
     */
    const auto sun = scene.CreateChild<SunLight>(Color{1, 1, 1}, 3.f);
    sun->position_.Set(3, 0, 4);
    sun->shadow_.far_plane_ = 10;
    sun->cast_shadow_       = true;
    if (!probe("sun", 0, kLit, 11)) {
        return false;
    }
    sun->visible_   = false;
    const auto spot = scene.CreateChild<SpotLight>(Color{1, 1, 1}, 3.f, 0, 0.7f, 0, 0);
    spot->position_.Set(3, 0, 4);
    spot->cast_shadow_       = true;
    spot->shadow_.far_plane_ = 12;
    if (!probe("spot", 0, 168, 12)) {
        return false;
    }
    spot->visible_  = false;
    const auto bulb = scene.CreateChild<PointLight>(Color{1, 1, 1}, 3.f, 0, 0);
    bulb->position_.Set(3, 0, 4);
    bulb->cast_shadow_       = true;
    bulb->shadow_.far_plane_ = 12;
    if (!probe("point", 0, 168, 13)) {
        return false;
    }
    key->visible_     = true;
    key->cast_shadow_ = false;
    if (!probe("independent light", kLit, 255, 13)) {
        return false;
    }
    target.UseDisplayOutput();
    std::printf("Verified WebGPU shadows, directional, cascaded, spot, point and depth reuse\n");
    return true;
}

}

#endif
