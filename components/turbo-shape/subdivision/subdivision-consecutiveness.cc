/**
 * @file subdivision-consecutiveness.cc
 * @brief Caches subdivision connectivity for repeated evaluations of changing controls.
 */

#include "subdivision-consecutiveness.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numeric>

namespace XOS::TS::Parallel {

/**
 * @brief Releases the resources held by this subdivision consecutiveness.
 */
SubdivisionConsecutiveness::~SubdivisionConsecutiveness() = default;

/**
 * @brief Restores the initial state.
 */
void SubdivisionConsecutiveness::Reset() {
    levels_.clear();
    scratch_.clear();
    level_       = 0;
    input_count_ = nfaces_ = nverts_ = 0;
    verts_.Clear();
    vertes_pre_face_.Clear();
    vert_indices_.Clear();
    uv_ = SubdivisionChannels{};
}

/**
 * @brief Retrieves the level of the subdivision consecutiveness.
 * @return Level.
 */
int SubdivisionConsecutiveness::Level() const {
    return level_;
}

/**
 * @brief Checks whether a complete topology plan has been installed.
 * @return True if positions can be evaluated without rebuilding connectivity.
 */
bool SubdivisionConsecutiveness::IsTopoBuilded() const {
    return level_ > 0 && !levels_.empty() && nverts_ && nfaces_;
}

/**
 * @brief Builds uniformly refined connectivity without invalidating a previous plan on failure.
 * @param info Borrowed control face sizes and ordered corner indices.
 * @param level Refinement or hierarchy level.
 * @return True on success, false if the input or operation is invalid.
 */
bool SubdivisionConsecutiveness::BuildTopo(const TopoInfo& info, int level) {
    if (level < 1 || info.nverts_ < 3 || !info.nfaces_ || !info.vertes_pre_face_ ||
        !info.vert_indices_) {
        return false;
    }
    std::span<const uint32_t> sizes(info.vertes_pre_face_, info.nfaces_);
    const auto                total = std::accumulate(sizes.begin(), sizes.end(), uint64_t(0));
    if (total == 0) {
        return false;
    }

    for (uint64_t count = total, step = 0; step < static_cast<unsigned>(level);
         ++step, count *= 4) {
        if (count > UINT32_MAX / 4) {
            return false;
        }
    }
    std::span<const uint32_t> indices(info.vert_indices_, static_cast<size_t>(total));
    std::vector<Detail::RefinementLevel::Pair> order;
    std::vector<Detail::RefinementLevel>       levels;
    std::vector<uint32_t>                      starts;
    /*
     * Keep the installed plan intact until every level of its replacement is valid.
     */
    MemNumber<uint32_t> degrees;
    MemNumber<uint32_t> previous;
    SubdivisionChannels charts;
    uint32_t            vertices = info.nverts_;
    for (int step = 0; step < level; ++step) {
        MemNumber<uint32_t> child;
        child.Resize(indices.size() * 4);
        std::vector<Detail::RefinementLevel::Pair> next;
        auto&                                      stencil = levels.emplace_back();
        if (!stencil.Build(
                vertices,
                sizes,
                indices,
                order,
                starts,
                {child.Data(), child.Count()},
                step + 1 < level ? &next : nullptr)) {
            return false;
        }
        if (!info.uv_.Empty() &&
            !stencil.InterpolateUV(
                step == 0 ? info.uv_ : charts.View(), charts, info.use_threads_)) {
            return false;
        }
        vertices = stencil.OutputSize();
        degrees.Resize(indices.size());
        std::fill_n(degrees.Data(), indices.size(), 4u);
        previous = std::move(child);
        sizes    = {degrees.Data(), degrees.Count()};
        indices  = {previous.Data(), previous.Count()};
        order    = std::move(next);
    }
    verts_.Resize(vertices);
    vertes_pre_face_ = std::move(degrees);
    vert_indices_    = std::move(previous);
    levels_          = std::move(levels);
    uv_              = std::move(charts);
    nverts_          = vertices;
    nfaces_          = static_cast<uint32_t>(sizes.size());
    input_count_     = info.nverts_;
    level_           = level;
    return true;
}

/**
 * @brief Evaluates the prepared topology using the supplied positions.
 * @param verts Borrowed, tightly packed XYZ triples for the control vertices.
 * @param nverts Number of control vertices in the installed plan.
 * @return True if the requested operation succeeds.
 */
bool SubdivisionConsecutiveness::Exec(const float* verts, uint32_t nverts) {
    return Evaluate(verts, nverts, true);
}

/**
 * @brief Evaluates the current representation at the requested input.
 * @param verts Borrowed, tightly packed XYZ triples for the control vertices.
 * @param nverts Number of control vertices in the installed plan.
 * @param parallel Allow independent ranges to use the configured worker pool.
 * @return True if the requested operation succeeds.
 */
bool SubdivisionConsecutiveness::Evaluate(const float* verts, uint32_t nverts, bool parallel) {
    if (!verts || !IsTopoBuilded() || nverts != input_count_) {
        return false;
    }

    /*
     * A failed drag must not poison the cached positions. Reject invalid components
     * before either working buffer receives any control data.
     */
    for (size_t i = 0; i < size_t(nverts) * 3; ++i) {
        if (!std::isfinite(verts[i])) {
            return false;
        }
    }

    /*
     * Alternate between the final allocation and one smaller scratch buffer.
     * Import raw floats by byte copy so no typed GLM objects alias the caller's array.
     */
    scratch_.resize(levels_.size() > 1 ? levels_[levels_.size() - 2].OutputSize() : input_count_);
    auto* source = levels_.size() % 2 ? scratch_.data() : verts_.Data();
    auto* target = levels_.size() % 2 ? verts_.Data() : scratch_.data();
    std::memmove(source, verts, size_t(nverts) * sizeof(PositionV3F32));
    for (const auto& level : levels_) {
        level.Evaluate(source, target, parallel);
        std::swap(source, target);
    }

    return true;
}
}
