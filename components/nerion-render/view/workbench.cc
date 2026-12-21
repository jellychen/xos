/**
 * @file workbench.cc
 * @brief Bake a neutral workbench sphere once for camera-relative geometry inspection.
 */

#include "workbench.h"
#include "../core/parallel-work.h"
#include "../scene/material/surface.h"

#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Extend a directional light lobe below the horizon.
 * @param cosine Signed cosine to the light or its reflection.
 * @param wrap Size of the source in the unit interval.
 * @return Normalized wrapped lighting weight.
 */
float WrappedLight(float cosine, float wrap) noexcept {
    const float width = 1.f + wrap;
    return std::clamp((cosine + wrap) / (width * width), 0.f, 1.f);
}

/**
 * @brief Approximate Blender Workbench studio lighting for a fixed dielectric.
 * @details Combine wrapped diffuse, normalized Blinn highlights and a broad reflected
 * lobe on the disk. The light rig is local to this renderer.
 * @param n Unit normal in the capture basis with the eye on positive Z.
 * @return Scene-linear clay color including the incident-angle response.
 */
glm::vec3 StudioColor(glm::vec3 n) {
    constexpr glm::vec3  kEye{0, 0, 1};
    constexpr float      kRoughness = 0.48f;
    constexpr std::array kLights{
        glm::vec4{-0.63f,  0.58f,  0.52f, 0.22f},
        glm::vec4{ 0.28f, -0.88f,  0.38f, 0.68f},
        glm::vec4{ 0.92f,  0.16f, -0.35f,  0.3f}
    };
    constexpr std::array kTint{
        glm::vec3{0.94f, 0.91f, 0.87f},
        glm::vec3{0.19f, 0.20f, 0.22f},
        glm::vec3{0.34f, 0.38f,  0.5f}
    };
    const auto reflected = glm::reflect(-kEye, n);
    glm::vec3  diffuse{0.055f};
    glm::vec3  specular{0.055f};
    for (std::size_t i = 0; i < kLights.size(); ++i) {
        const auto light  = glm::normalize(glm::vec3{kLights[i]});
        const auto cosine = glm::dot(light, n);
        const auto wrap   = kLights[i].w;
        diffuse += kTint[i] * WrappedLight(cosine, wrap);
        const auto gloss     = (1.f - wrap) * (1.f - kRoughness);
        const auto exponent  = std::exp2(1.f + 10.f * gloss);
        const auto alignment = glm::max(0.f, glm::dot(glm::normalize(light + kEye), n));
        const auto highlight =
            std::pow(alignment, exponent) * glm::max(cosine, 0.f) * (1.f + exponent / 8.f);
        const auto environment =
            WrappedLight(glm::dot(light, reflected), glm::mix(wrap, 1.f, kRoughness));
        specular += kTint[i] * glm::mix(highlight, environment, wrap * wrap);
    }
    const auto reflectance = glm::mix(0.05f, 1.f, std::exp2(-8.35f * n.z) * (1.f - kRoughness));
    return 0.78f * (1.f - reflectance) * diffuse + reflectance * specular;
}

/**
 * @brief Match the half-percent rim inset of the native material capture.
 * @return Shared half-float matcap without any dependency on scene lights.
 */
std::shared_ptr<const MeshMaterial> StudioMaterial() {
    constexpr int              kSize = 256;
    std::vector<std::uint16_t> pixels(kSize * kSize * 4);
    ParallelForRanges(0, kSize, 8, [&](int begin, int end) {
        for (int y = begin; y < end; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const auto xy =
                    (glm::vec2{x + 0.5f, kSize - y - 0.5f} / float(kSize) - 0.5f) / 0.495f;
                const auto z      = std::sqrt(std::max(0.f, 1.f - glm::dot(xy, xy)));
                const auto rgb    = StudioColor(glm::normalize(glm::vec3{xy, z}));
                auto*      target = pixels.data() + 4 * (y * kSize + x);
                for (unsigned c = 0; c < 3; ++c) {
                    target[c] = glm::packHalf1x16(rgb[c]);
                }
                target[3] = glm::packHalf1x16(1.f);
            }
        }
    });
    MeshMatcapMaterial clay;
    clay.fog_          = false;
    clay.double_sided_ = true;
    clay.matcap_       = Texture::FromRgba16f({kSize, kSize}, std::move(pixels));
    return std::make_shared<const MeshMaterial>(std::move(clay));
}

}  // namespace

/**
 * @brief Resolve the workbench surface without touching any scene-level override.
 * @param style Inspection shading requested by the viewport.
 * @return Immutable material retained independently of the displayed model.
 */
std::shared_ptr<const MeshMaterial> WorkbenchMaterial(WorkbenchStyle style) {
    switch (style) {
    case WorkbenchStyle::STUDIO: {
        static const auto kStudio = StudioMaterial();
        return kStudio;
    }
    case WorkbenchStyle::NORMAL: {
        static const auto kNormals = [] {
            MeshNormalMaterial normal;
            normal.fog_          = false;
            normal.double_sided_ = true;
            return std::make_shared<const MeshMaterial>(std::move(normal));
        }();
        return kNormals;
    }
    case WorkbenchStyle::WIREFRAME: {
        static const auto kEdges = [] {
            MeshBasicMaterial edges;
            edges.fog_       = false;
            edges.wireframe_ = true;
            return std::make_shared<const MeshMaterial>(std::move(edges));
        }();
        return kEdges;
    }
    }
    throw std::invalid_argument("Unsupported workbench style");
}

}  // namespace XOS::Nerion::Detail
