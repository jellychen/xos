/**
 * @file view-response.cc
 * @brief Evaluate view-dependent material signals on CPU rays.
 */

#include "view-response.h"

#include <glm/geometric.hpp>
#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Remap a shared or individual expression with identical interpolation rules.
 * @param slot Active material input.
 * @param gain Program output before scalar-to-color conversion.
 * @return Final multiplier for the requested channel.
 */
glm::vec3 ViewResponse::ApplyProgram(Slot slot, glm::vec3 gain) const noexcept {
    const auto& term = terms_[slot];
    if (term[1].w == 0) {
        return gain;
    }
    const float t = term[1].w > 0 ? std::clamp(gain.x, 0.f, 1.f) : gain.x;
    return glm::mix(glm::vec3{term[1]}, glm::vec3{term[2]}, t);
}

/**
 * @brief Evaluate the response before interpolating its precomputed endpoint colors.
 * @param slot Surface input to evaluate.
 * @param normal Oriented shading normal.
 * @param view Direction to the previous vertex.
 * @param front True for an exterior incident ray.
 * @param distance Length of the ray from the last path vertex.
 * @param path Ray classification and counters for the active segment.
 * @param camera Hit coordinates in the camera frame.
 * @param point Geometric frame before evaluating any leaf-specific normal map.
 * @param masks Filtered RGBA views shared by all programs at this intersection.
 * @param views Complete texture table borrowed from the current closure set.
 * @return Scene-linear multiplier for the selected input.
 */
glm::vec3 ViewResponse::Evaluate(
    Slot                       slot,
    glm::vec3                  normal,
    glm::vec3                  view,
    bool                       front,
    float                      distance,
    const LightPathState&      path,
    glm::vec3                  camera,
    const ShadingPoint&        point,
    std::span<const glm::vec4> masks,
    ShaderProgram::ImageViews  views) const noexcept {
    const auto& term = terms_[slot];
    const float code = term[0].w;
    if (code == 0) {
        return glm::vec3{1};
    }
    if (code == kProgram) {
        const auto gain = programs_[slot]->Evaluate(
            distance, std::abs(glm::dot(normal, view)), front, path, masks, camera, point, views);
        return ApplyProgram(slot, gain);
    }
    if (code == kFalloff) {
        /*
         * A distant source uses the maximum float sentinel. Leave it untouched
         * before squaring to avoid an undefined ratio of infinities.
         */
        const auto law  = term[0];
        float      gain = law.z;
        if (distance < std::numeric_limits<float>::max()) {
            const float squared = distance * distance;
            gain *= law.x == 0 ? 1.f : law.x == 1 ? distance : squared;
            if (law.y > 0) {
                gain *= squared / (law.y + squared);
            }
        }
        if (term[1].w == 0) {
            return glm::vec3{gain};
        }
        return glm::mix(
            glm::vec3{term[1]},
            glm::vec3{term[2]},
            term[1].w > 0 ? std::clamp(gain, 0.f, 1.f) : gain);
    }
    const auto  axis   = term[1].w != 0 ? glm::vec3{term[0]} : normal;
    const float cosine = std::abs(glm::dot(axis, view));
    const float weight = ShaderProgram::Incidence(code, cosine, front);
    return glm::mix(glm::vec3{term[1]}, glm::vec3{term[2]}, weight);
}

/**
 * @brief Compute the exact allocation for fixed material data and optional programs.
 * @return Number of packed rows.
 */
unsigned ViewResponse::TraceRows() const noexcept {
    unsigned count = COUNT * 3;
    if (normal_program_) {
        count += static_cast<unsigned>(normal_program_->Rows().size());
    }
    for (const auto& program : programs_) {
        if (program) {
            count += static_cast<unsigned>(program->Rows().size());
        }
    }
    return count;
}

/**
 * @brief Relocate virtual addresses relative to the start of each channel.
 * @param rows Trace storage reserved by the scene packer.
 */
void ViewResponse::PackTrace(std::span<glm::vec4> rows) const noexcept {
    Pack(rows.first<COUNT * 3>());
    std::size_t cursor = COUNT * 3;
    if (normal_program_) {
        const auto code = normal_program_->Rows();
        std::ranges::copy(code, rows.begin() + cursor);
        cursor += code.size();
    }
    for (unsigned slot = 0; slot < COUNT; ++slot) {
        if (!programs_[slot]) {
            continue;
        }
        const auto code  = programs_[slot]->Rows();
        rows[slot * 3].x = static_cast<float>(cursor - slot * 3);
        rows[slot * 3].y = static_cast<float>(code.size());
        std::ranges::copy(code, rows.begin() + cursor);
        cursor += code.size();
    }
}

}
