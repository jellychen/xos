/**
 * @file heat.cc
 * @brief Solves visibility-weighted bone heat diffusion on checked closed meshes.
 */

#include "rig/state.h"

#include "rig/transfer/surface.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include <Eigen/SparseCholesky>

namespace XOS::TS::Rig::Detail {

namespace {

/**
 * @brief Signed cotangent stiffness, stored once in the lower triangle.
 */
using Term = Eigen::Triplet<double>;

/**
 * @brief Adds one triangle's stiffness and mixed dual areas.
 * @param surface Checked triangulated rest surface.
 * @param ids Triangle corners.
 * @param terms Symmetric matrix triplets in lower-triangular order.
 * @param area Four times the mixed Voronoi area per point.
 */
void Accumulate(
    const SurfaceIndex&            surface,
    const std::array<uint32_t, 3>& ids,
    std::vector<Term>&             terms,
    std::vector<double>&           area) {
    const glm::dvec3 a = surface.points_[ids[0]], b = surface.points_[ids[1]],
                     c              = surface.points_[ids[2]];
    const double          twiceArea = glm::length(glm::cross(b - a, c - a));
    std::array<double, 3> products{};
    int                   obtuse = -1;
    for (int k = 0; k < 3; ++k) {
        const int        i = ids[k], j = ids[(k + 1) % 3], l = ids[(k + 2) % 3];
        const glm::dvec3 p = surface.points_[i], q = surface.points_[j], r = surface.points_[l];
        const double     cotangent = glm::dot(q - p, r - p) / twiceArea;
        if (cotangent < 0) {
            obtuse = k;
        }
        products[k] = cotangent * Math::Nearest::Squared(q - r);
        terms.emplace_back(j, j, 0.5 * cotangent);
        terms.emplace_back(l, l, 0.5 * cotangent);
        terms.emplace_back(std::max(j, l), std::min(j, l), -0.5 * cotangent);
    }

    /*
     * Multiplying each row by its mass makes the screened Laplacian symmetric.
     * An obtuse triangle assigns half its area to the obtuse corner.
     */
    for (int k = 0; k < 3; ++k) {
        area[ids[k]] += obtuse >= 0 ? twiceArea * (k == obtuse ? 1 : 0.5)
                                    : 0.5 * (products[(k + 1) % 3] + products[(k + 2) % 3]);
    }
}

/**
 * @brief Finds tied closest heat sources without looking through the mesh.
 * @param surface Read-only rest acceleration data.
 * @param bones Parent-first rest segments.
 * @param active Unlocked bones eligible to supply heat.
 * @param vertex Logical vertex to seed.
 * @param costs Reused scratch indexed by bone.
 * @param seeds Per-bone lists receiving visible source vertices.
 * @return Screen coefficient before area weighting.
 */
double Seed(
    const SurfaceIndex&                 surface,
    std::span<const Bone>               bones,
    std::span<const BoneId>             active,
    uint32_t                            vertex,
    std::vector<double>&                costs,
    std::vector<std::vector<uint32_t>>& seeds) {
    const glm::dvec3 p       = surface.points_[vertex];
    double           nearest = std::numeric_limits<double>::infinity();
    for (const auto i : active) {
        const auto   delta  = p - Math::Nearest::OnSegment(p, bones[i].head_, bones[i].tail_);
        const double length = glm::length(delta);
        const double cosine = length > 0 ? glm::dot(surface.normals_[vertex], delta / length) : 1;
        costs[i]            = 2 * length / (1.001 + cosine);
        nearest             = std::min(nearest, costs[i]);
    }

    size_t count = 0;
    for (const auto i : active) {
        if (costs[i] > nearest * 1.0001) {
            continue;
        }
        const auto edge  = Math::Nearest::OnSegment(p, bones[i].head_, bones[i].tail_) - p;
        double     limit = 1 - 1e-6;
        if (glm::dot(edge, surface.normals_[vertex]) > 0 ||
            surface.Ray(p, edge, limit, vertex) != UINT32_MAX) {
            continue;
        }
        seeds[i].push_back(vertex);
        ++count;
    }
    nearest = std::max(1e-4, nearest);
    return count / (nearest * nearest);
}

}

/**
 * @brief Reuses one sparse factorization and one RHS per active bone.
 * @param state Checked rest mesh, armature and locks.
 * @param output Empty private workspace populated in selection order.
 * @param selection Requested vertex indices. An empty view computes every row.
 * @return Failure if a source-free component, bad solve or empty row is encountered.
 */
Result AutoBind(const State& state, Rows& output, std::span<const uint32_t> selection) {
    if (!state.objects_.empty()) {
        output.resize(selection.empty() ? state.rest_->Vertices().Count() : selection.size());
        // Preserve the caller's row order, including an interleaved selection.
        std::vector<uint32_t> offsets{0};
        for (const auto& object : state.objects_) {
            offsets.push_back(offsets.back() + object->Vertices().Count());
        }
        std::vector<std::vector<uint32_t>> slots(state.objects_.size());
        for (uint32_t i = 0; i < selection.size(); ++i) {
            auto it = std::ranges::upper_bound(offsets, selection[i]);
            if (it == offsets.end()) {
                return {Status::INVALID, selection[i]};
            }
            slots[size_t(it - offsets.begin() - 1)].push_back(i);
        }
        State part;
        part.bones_  = state.bones_;
        part.locked_ = state.locked_;
        for (size_t i = 0; i < state.objects_.size(); ++i) {
            if (!selection.empty() && slots[i].empty()) {
                continue;
            }
            part.rest_ = state.objects_[i];
            std::vector<uint32_t> local;
            for (auto slot : slots[i]) {
                local.push_back(selection[slot] - offsets[i]);
            }
            Rows solved;
            auto status = AutoBind(part, solved, local);
            if (!status) {
                if (status.vertex_ != UINT32_MAX) {
                    status.vertex_ += offsets[i];
                }
                return status;
            }
            for (uint32_t j = 0; j < solved.size(); ++j) {
                output[selection.empty() ? offsets[i] + j : slots[i][j]] = solved.Ref(j);
            }
        }
        return {};
    }
    const size_t vertices = state.rest_->Vertices().Count();
    const size_t count    = selection.empty() ? vertices : selection.size();
    const auto   vertex = [&](uint32_t slot) { return selection.empty() ? slot : selection[slot]; };

    /*
     * A locked group must not compete for the remaining paint budget. Keep
     * original bone IDs so sparse rows can be merged without a remap.
     */
    std::vector<BoneId> active;
    active.reserve(state.bones_.size());
    for (BoneId id = 0; id < state.bones_.size(); ++id) {
        if (!state.locked_[id]) {
            active.push_back(id);
        }
    }
    if (active.empty()) {
        return {Status::LOCKED};
    }
    output.resize(count);
    if (active.size() == 1) {
        for (size_t i = 0; i < count; ++i) {
            output[i].push_back({active.front(), 1});
        }
        return {};
    }
    SurfaceIndex surface;
    if (vertices > INT_MAX || !surface.Build(*state.rest_) ||
        surface.triangles_.size() > (INT_MAX - vertices) / 9) {
        return {Status::INVALID};
    }

    std::vector<double> area(vertices), costs(state.bones_.size());
    std::vector<Term>   terms;
    terms.reserve(9 * surface.triangles_.size() + vertices);
    for (const auto& ids : surface.triangles_) {
        Accumulate(surface, ids, terms, area);
    }
    std::vector<std::vector<uint32_t>> seeds(state.bones_.size());
    std::vector<double>                screen(vertices);
    for (uint32_t v = 0; v < vertices; ++v) {
        screen[v] = area[v] * Seed(surface, state.bones_, active, v, costs, seeds);
        terms.emplace_back(v, v, screen[v]);
    }

    /*
     * Store the shared source lists sparsely. Dividing the forcing by their
     * multiplicity preserves symmetry between equally close segments.
     */
    std::vector<uint32_t> ties(vertices);
    for (const auto& source : seeds) {
        for (auto v : source) {
            ++ties[v];
        }
    }
    Eigen::SparseMatrix<double> matrix(vertices, vertices);
    matrix.setFromTriplets(terms.begin(), terms.end());
    std::vector<Term>().swap(terms);
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver;
    solver.compute(matrix);
    if (solver.info() != Eigen::Success || !(solver.vectorD().minCoeff() > 0)) {
        return {Status::INVALID_WEIGHTS};
    }

    Eigen::VectorXd rhs(vertices);
    for (const auto bone : active) {
        if (seeds[bone].empty()) {
            continue;
        }
        rhs.setZero();
        for (const auto v : seeds[bone]) {
            rhs[v] = screen[v] / ties[v];
        }
        const Eigen::VectorXd values = solver.solve(rhs);
        if (solver.info() != Eigen::Success || !values.allFinite() ||
            (matrix.selfadjointView<Eigen::Lower>() * values - rhs).norm() >
                1e-7 * std::max(1.0, rhs.norm())) {
            return {Status::INVALID_WEIGHTS};
        }
        /*
         * Diffusion still sees the entire mesh. A selection only needs storage
         * for its requested rows and retains the global boundary conditions.
         */
        for (uint32_t slot = 0; slot < count; ++slot) {
            const double value = std::min(1.0, values[vertex(slot)]);
            if (value > 0.025) {
                const double weight = value < 0.05 ? 2 * (value - 0.025) : value;
                output[slot].push_back({bone, weight});
            }
        }
    }
    for (uint32_t slot = 0; slot < count; ++slot) {
        if (!Normalize(output[slot], state.bones_.size())) {
            return {Status::INVALID_WEIGHTS, vertex(slot)};
        }
    }
    return {};
}

}
