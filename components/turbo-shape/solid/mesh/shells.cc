/**
 * @file shells.cc
 * @brief Checks source contact before fitting and extracts disjoint components with cavity depth.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "shells.h"
#include "solid/topo/shell-audit.h"

#include <cmath>
#include <numbers>
#include <glm/common.hpp>

namespace XOS::TS::Solid::Detail::Fit {

namespace {
/**
 * @brief Measures the solid-angle winding of a point strictly away from the shell.
 * @param part Dense outward shell with an independent separation proof.
 * @param p A vertex on another shell.
 * @param budget Shared work budget.
 * @return Containment, or no value on cancellation or ambiguous winding.
 */
std::optional<bool> Contains(const MeshRepair& part, Point p, Budget& budget) {
    if (!budget.Allow(part.triangles_.size())) {
        return std::nullopt;
    }
    const auto& v   = part.positions_;
    double      sum = 0.;
    for (auto t : part.triangles_) {
        const auto   a = v[t.x] - p, b = v[t.y] - p, c = v[t.z] - p;
        const double x = glm::length(a), y = glm::length(b), z = glm::length(c);
        const double num = glm::dot(a, glm::cross(b, c));
        const double den = x * y * z + glm::dot(a, b) * z + glm::dot(b, c) * x + glm::dot(c, a) * y;
        sum += std::atan2(num, den);
    }
    if (std::abs(sum) < 1.e-6) {
        return false;
    }
    if (std::abs(sum - 2. * std::numbers::pi) < 1.e-6) {
        return true;
    }
    return std::nullopt;
}
}

/**
 * @brief Checks every fan and every pair of nearby triangles, including distinct components.
 * @param mesh Detached source.
 * @param group Dense encounter-ordered group ids.
 * @param budget Cancellation and work limits.
 * @return Compact component buffers with computed depths, or no value on invalid input.
 */
std::optional<Shells> Separate(const MeshRepair& mesh, std::vector<Index> group, Budget& budget) {
    if (group.empty() || group.size() != mesh.triangles_.size()) {
        return std::nullopt;
    }
    const auto count = *std::max_element(group.begin(), group.end()) + 1;
    if (count > group.size() / 4 || !budget.Allow()) {
        return std::nullopt;
    }
    Shells result;
    result.parts_.resize(count);
    result.depth_.resize(count);
    std::vector<Index> owner(mesh.positions_.size(), kNone), local(owner.size());
    std::vector<Point> low(count, Point(1.e100)), high(count, Point(-1.e100));
    for (std::size_t i = 0; i < group.size(); ++i) {
        const auto g    = group[i];
        auto&      part = result.parts_[g];
        auto       t    = mesh.triangles_[i];
        if (!(glm::length(Cross(mesh, t)) > 0.)) {
            return std::nullopt;
        }
        for (int k = 0; k < 3; ++k) {
            const auto id = t[k];
            if (owner[id] == kNone) {
                owner[id]    = g;
                local[id]    = Index(part.positions_.size());
                const auto p = mesh.positions_[id];
                part.positions_.push_back(p);
                low[g]  = glm::min(low[g], p);
                high[g] = glm::max(high[g], p);
            } else if (owner[id] != g) {
                return std::nullopt;
            }
            t[k] = local[id];
        }
        part.triangles_.push_back(t);
    }
    for (Index i = 0; i < count; ++i) {
        const auto& part = result.parts_[i];
        if (!ClosedTriangleFans(part.positions_.size(), part.triangles_)) {
            return std::nullopt;
        }
        result.size_ = std::max(result.size_, glm::length(high[i] - low[i]));
    }
    if (!budget.Allow() ||
        !SeparatedShell(
            mesh.positions_, mesh.triangles_, {}, std::max(1.e-12, result.size_ * 1.e-12))) {
        return std::nullopt;
    }

    /*
     * Once surfaces cannot touch, one point suffices for a whole connected shell.
     * Strict box inclusion also avoids expensive winding queries on separate pieces.
     */
    for (Index i = 0; i < count; ++i) {
        if (!budget.Allow(count)) {
            return std::nullopt;
        }
        for (Index j = 0; j < count; ++j) {
            if (i == j || glm::any(glm::lessThan(low[i], low[j])) ||
                glm::any(glm::greaterThan(high[i], high[j]))) {
                continue;
            }
            const auto inside =
                Contains(result.parts_[j], result.parts_[i].positions_.front(), budget);
            if (!inside) {
                return std::nullopt;
            }
            result.depth_[i] += *inside;
        }
    }
    result.group_ = std::move(group);
    return result;
}

}
