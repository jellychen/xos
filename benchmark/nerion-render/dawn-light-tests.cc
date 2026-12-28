/**
 * @file dawn-light-tests.cc
 * @brief Verify the WebGPU reflection direction, atlas filtering and GGX footprint.
 */

#include "dawn-light-tests.h"

#if defined(NXR_RENDER_HAS_DAWN)
#include "../../components/nerion-render/render.h"
#include "../../components/nerion-render/scene/image-sampler.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Test {

/**
 * @brief Isolate indirect reflection and the direct highlight on the same live material.
 * @param renderer Persistent Dawn target shared with the other readback tests.
 * @throws std::runtime_error For unexpected linear RGB, filter response or pipeline count.
 */
void CheckDawnLighting(WebGpuRenderer& renderer) {
    /*
     * An odd width gives the probe a centered view ray. Choose a row away from
     * the diagonal so all four derivative lanes are on one triangle, even with MSAA.
     */
    constexpr int kWidth  = 17;
    constexpr int kOffset = 4 * (4 * kWidth + kWidth / 2);
    const auto    builds  = renderer.ForwardPipelineBuildCount();
    renderer.SetSize(kWidth, kWidth);
    renderer.UseLinearOutput();
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 12.f};
    camera.position_.Set(0, 0, 4);
    Scene       scene;
    ShaderGraph graph;
    const auto  plane  = std::make_shared<PlaneGeometry>(2, 2);
    const auto  width  = graph.Multiply(graph.LightPath(), 1.f);
    const auto  glossy = graph.GlossyNode({1, 1, 1}, width);
    const auto  mesh   = scene.CreateChild<Mesh>(plane, graph.Compile(glossy));
    const auto  draw   = [&](float roughness) {
        graph.Set(width, "b", roughness);
        mesh->SetMaterial(graph.Compile(glossy));
        return renderer.RenderToImage(scene, camera);
    };

    /*
     * A white multiple-scattering glossy lobe retains unit energy. Aim its
     * mirror direction at the brightest studio panel, then broaden it toward
     * the normal. Fractional bands test filtering between independent taps.
     */
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.25f;
    const glm::vec3     view{0, 0, 1};
    const auto          key    = glm::normalize(glm::vec3{0.45f, 0.65f, 0.65f});
    const auto          normal = glm::normalize(view + key);
    std::array<Vec3, 4> normals;
    normals.fill({normal.x, normal.y, normal.z});
    plane->SetNormals(normals);
    int maximum = 0;
    for (const float r : {0.37f, 0.45f, 0.68f, 0.92f, 1.f}) {
        const auto image = draw(r);
        const auto ray =
            glm::normalize(glm::mix(glm::reflect(-view, normal), normal, r * r * r * r));
        const auto value = Detail::SampleEnvironmentAtlas(
            *scene.environment_->Atlas(), ray, {0, 0, 0, 1}, r * (2 - r));
        for (int c = 0; c < 3; ++c) {
            const auto expected = int(
                std::lround(255.f * std::clamp(value[c] * scene.environment_intensity_, 0.f, 1.f)));
            maximum = std::max(maximum, std::abs(int(image.pixels_.at(kOffset + c)) - expected));
        }
    }
    if (maximum > 3) {
        throw std::runtime_error(
            "Dawn glossy reflection maximum byte error " + std::to_string(maximum));
    }

    /*
     * With no IBL, the directional highlight at the middle column should
     * match a flat plane authored with the analytically filtered width.
     * Across one pixel x changes by 2 * 0.8 / width before normalization.
     */
    scene.environment_.reset();
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 0.015f)->position_.Set(0, 0, 4);
    constexpr float kAuthored = 0.22f;
    const float     step      = 1.6f / kWidth;
    const float     footprint = step / std::hypot(step, 0.6f);
    const float     slope     = kAuthored * kAuthored;
    const float     filtered  = std::sqrt(std::sqrt(slope * slope + footprint * footprint / 12));
    normals.fill({0, 0, 1});
    plane->SetNormals(normals);
    const int standard = draw(kAuthored + footprint).pixels_.at(kOffset);
    const int quality  = draw(filtered).pixels_.at(kOffset);
    normals[0] = normals[3] = {-0.8f, 0, 0.6f};
    normals[1] = normals[2] = {0.8f, 0, 0.6f};
    plane->SetNormals(normals);
    const int first = draw(kAuthored).pixels_.at(kOffset);
    scene.SetHighQualityRendering();
    const int second = draw(kAuthored).pixels_.at(kOffset);
    renderer.UseDisplayOutput();
    std::cout << "WebGPU environment max byte error " << maximum << ", direct GGX " << first << "/"
              << second << ", flat controls " << standard << "/" << quality << '\n';
    if (quality <= standard + 8 || std::abs(first - standard) > 3 ||
        std::abs(second - quality) > 3 || renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Dawn direct GGX footprint, quality toggle or PSO reuse failed");
    }
}

}
#endif
