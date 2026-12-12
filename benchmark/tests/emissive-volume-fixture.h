/**
 * @file emissive-volume-fixture.h
 * @brief Regression coverage for dense world-space light sources.
 */

#ifndef NXR_BENCHMARK_TESTS_EMISSIVE_VOLUME_FIXTURE_H
#define NXR_BENCHMARK_TESTS_EMISSIVE_VOLUME_FIXTURE_H

#include "../../components/nerion/postprocess/pass/emissive-lighting.h"
#include "../../components/nerion/postprocess/pass/emissive-volume.h"
#include "../../components/nerion/postprocess/pass/world-occluder-partitions.h"
#include "../../components/nerion/scene/geometry.h"
#include "../../components/nerion/scene/material/standard.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace XOS::Nerion::test {

/**
 * @brief A twelve-triangle draw may still have gaps, duplicate faces or a skewed corner.
 * @details Validate the proxy topology before testing radiance through the lighting pass.
 */
inline void VerifyEmitterTopology() {
    const Detail::EmissiveVolume box{
        {-1, -2, 0},
        { 1,  2, 1},
        { 1,  1, 1}
    };
    std::vector<glm::vec4> records;
    box.Append(glm::mat3{1}, glm::vec3{}, records);
    std::array<glm::vec3, 36> points;
    if (records.size() != 48) {
        throw std::runtime_error("A rectangular emitter requires twelve triangle records");
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        /*
         * The fourth vector in each triangle stores radiance, not a vertex.
         */
        points[i] = glm::vec3{records[4 * (i / 3) + i % 3]};
    }
    Detail::EmissiveVolume fitted;
    if (!fitted.Fit(points) || fitted.low_ != box.low_ || fitted.high_ != box.high_) {
        throw std::runtime_error("A closed rectangular emitter failed to round-trip");
    }
    auto damaged = points;
    std::copy_n(points.begin(), 3, damaged.begin() + 3);
    if (fitted.Fit(damaged)) {
        throw std::runtime_error("Duplicated triangles hid a missing half-face");
    }
    damaged = points;
    damaged.front().x += 0.25f;
    if (fitted.Fit(damaged)) {
        throw std::runtime_error("A displaced corner was filled by an emissive proxy");
    }
    damaged.front().x = std::numeric_limits<float>::quiet_NaN();
    if (fitted.Fit(damaged)) {
        throw std::runtime_error("A nonfinite emitter entered the world lighting buffer");
    }
}

/**
 * @brief Exercise the light budget, radiance conservation and separation between panels.
 * @details Rotate the bank into a different world axis and alternate the emission
 * channels so a missing panel or an accidental merge over a gap is observable.
 */
inline void VerifyEmissiveVolumes() {
    VerifyEmitterTopology();
    const auto                      box = Geometry::Box(1, 2, 0.125f);
    Detail::WorldOccluderPartitions partitions;
    const auto                      verify = [&](float spacing, bool refine, bool compact) {
        std::vector<Detail::Draw> draws;
        for (unsigned i = 0; i < 8; ++i) {
            MeshStandardMaterial surface;
            surface.double_sided_ = true;
            surface.emissive_ = i & 1 ? Color{0, 1, 0, 1} : Color{1, 0, 0, 1};
            Detail::Matrix model{1};
            model[0] = {0, 0, -1, 0};
            model[2] = {1, 0, 0, 0};
            model[3] = {5, 1, -float(i) * spacing, 1};
            draws.push_back(
                Detail::Draw{
                                         .geometry_  = box,
                                         .material_  = Detail::DrawMaterial{surface},
                                         .transform_ = model,
                                         .model_     = model,
                                         .range_     = box->GetDrawRange(),
                });
        }
        ScreenSpaceIndirectLightOptions options;
        options.refine_world_diffuse_patches_ = refine;
        const Detail::EmissiveLighting lights{draws, partitions, &options};
        lights.MarkSources(draws);
        const auto records = lights.Packed();
        const auto marked = std::ranges::count(draws, true, &Detail::Draw::world_emitter_);
        if (records.empty() || records[0].z != 48 || marked != (compact ? 8 : 4)) {
            throw std::runtime_error("Unexpected light budget or double-counted screen emitter");
        }
        if (!compact) {
            return;
        }

        /*
         * Integrate one exterior face of the rotated bank. Its area is sixteen
         * square units, divided equally between the red and green sources.
         */
        glm::vec3 energy{};
        for (std::size_t triangle = 0; triangle < 48; ++triangle) {
            const auto start = 1 + 4 * triangle;
            const auto a     = glm::vec3{records[start]};
            const auto b     = glm::vec3{records[start + 1]};
            const auto c     = glm::vec3{records[start + 2]};
            if (a.x == 5.0625f && b.x == a.x && c.x == a.x) {
                const float area = 0.5f * glm::length(glm::cross(b - a, c - a));
                energy += area * glm::vec3{records[start + 3]};
            }
        }
        if (glm::length(energy - glm::vec3{8, 8, 0}) > 1e-4f) {
            throw std::runtime_error("Light clustering changed integrated face radiance");
        }
    };
    verify(1.0f, true, true);
    verify(1.25f, true, false);
    verify(1.0f, false, false);
}

}  // namespace XOS::Nerion::test
#endif
