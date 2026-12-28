/**
 * @file translation-net.cc
 * @brief Builds the translational branch of a rational curve sweep.
 * @details Adapted from SMLib CreateSweepSurface and N_CreateTransSweepSrf. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "translation-net.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>

namespace XOS::TS::Solid {

/**
 * @brief Unweights one section tile at a time and reapplies the product after Cartesian addition.
 * @param u Section knots.
 * @param section Section controls in homogeneous coordinates.
 * @param v Trajectory knots.
 * @param trajectory Trajectory controls in homogeneous coordinates.
 * @param origin Offset subtracted from trajectory points before addition.
 * @return U-fast tensor or no value for invalid weights, excess size or cancellation.
 */
std::optional<Tensor> Detail::TranslationNet(
    const Basis&                u,
    std::span<const glm::dvec4> section,
    const Basis&                v,
    std::span<const glm::dvec4> trajectory,
    glm::dvec3                  origin) {
    constexpr std::size_t kBudget = 1u << 20;
    if (section.empty() || trajectory.empty() || section.size() != u.Count() ||
        trajectory.size() != v.Count() || section.size() > kBudget / trajectory.size() ||
        WorkScope::Cancelled()) {
        return {};
    }
    /*
     * A Bezier section fits on the stack. Longer sections are converted in
     * tiles, so an unusually wide section needs no second full-size buffer.
     */
    std::array<glm::dvec4, 32> row;
    Tensor                     net{
                            {u, v},
                            {}
    };
    net.controls_.resize(section.size() * trajectory.size());
    for (std::size_t start = 0; start < section.size(); start += row.size()) {
        const auto count = std::min(section.size() - start, row.size());
        for (std::size_t i = 0; i < count; ++i) {
            const auto h = section[start + i];
            if (!(h.w > 0.)) {
                return {};
            }
            row[i] = glm::dvec4(glm::dvec3(h) * (1. / h.w), h.w);
        }
        auto* out = net.controls_.data() + start;
        for (std::size_t j = 0; j < trajectory.size(); ++j) {
            const auto h = trajectory[j];
            if (!(h.w > 0.) || (j % 128 == 0 && WorkScope::Cancelled())) {
                return {};
            }
            const auto shift = glm::dvec3(h) * (1. / h.w) - origin;
            for (std::size_t i = 0; i < count; ++i) {
                const auto weight = row[i].w * h.w;
                out[j * section.size() + i] =
                    glm::dvec4((glm::dvec3(row[i]) + shift) * weight, weight);
            }
        }
    }
    return net;
}

/**
 * @brief Creates an untrimmed translation surface using the original trajectory origin.
 * @param profile Positive-weight section.
 * @param trajectory Positive-weight displacement in world coordinates.
 * @return Checked rational tensor or failure.
 */
Surface Surface::TranslateNurbs(const Curve& profile, const Curve& trajectory) {
    auto net = Detail::TranslationNet(
        profile.Space(), profile.Controls(), trajectory.Space(), trajectory.Controls());
    return net ? Nurbs(std::move(*net)) : Surface{};
}

}
