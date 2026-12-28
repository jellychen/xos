/**
 * @file channels.cc
 * @brief Filter scalar masks by adjacency and update vertex paint on isolated property pages.
 */
#include "channels.h"
#include "surface/mesh.h"
#include "sculpter/sculpter.h"
#include <algorithm>
#include <cmath>
#include <glm/common.hpp>

namespace XOS::TS::Sculpter {
namespace {

using Vertex           = TS::Surface::Vertex;
constexpr auto kMask   = "v:sculpt:mask";
constexpr auto kPaint  = "v:topo:color";
constexpr auto kGroups = "f:sculpt:set";

/** @brief Read an immutable one-ring to avoid order-dependent propagation within a pass. */
float Filter(const auto& source, Vertex vertex, const auto& weights, ChannelEdit edit) {
    const float value = weights ? weights[vertex] : 0.f;
    switch (edit) {
    case ChannelEdit::INVERT_MASK:   return 1.f - value;
    case ChannelEdit::BOUNDARY_MASK: return source.IsBoundary(vertex) ? 1.f : value;
    case ChannelEdit::SHARPEN:       return std::clamp(2.f * value - .5f, 0.f, 1.f);
    case ChannelEdit::GROW:
    case ChannelEdit::SHRINK:
    case ChannelEdit::SOFTEN:        break;
    default:                         return value;
    }
    if ((edit == ChannelEdit::SHRINK && value == 0) || (edit == ChannelEdit::GROW && value == 1)) {
        return value;
    }
    float total = value;
    int   count = 1;
    for (const auto other : source.Vertices(vertex)) {
        const auto w = weights[other];
        if (edit == ChannelEdit::GROW) {
            total = std::max(total, w);
        } else if (edit == ChannelEdit::SHRINK) {
            total = std::min(total, w);
        } else {
            total += w;
            ++count;
        }
    }
    return total / count;
}

/** @brief Treat the selected group as the union of its incident corners. */
float GroupWeight(const auto& source, Vertex vertex, const auto& groups, int group) {
    for (const auto face : source.Faces(vertex)) {
        if (groups[face] == group) {
            return 1.f;
        }
    }
    return 0.f;
}

/**
 * @brief Restrict neighborhood queries to nonzero vertices and their one-ring.
 * @param source Immutable input, including the current mask.
 * @param edit Operations that map an all-zero neighborhood to zero.
 * @param candidates Output vertex ids, discarded when coverage is dense.
 * @param stop Worker cancellation.
 * @return True for complete sparse coverage, false to run the dense filter.
 */
bool SparseRegion(
    const auto&            source,
    ChannelEdit            edit,
    std::vector<uint32_t>& candidates,
    std::stop_token        stop) {
    if (edit != ChannelEdit::GROW && edit != ChannelEdit::SHRINK && edit != ChannelEdit::SHARPEN &&
        edit != ChannelEdit::SOFTEN) {
        return false;
    }
    const auto weights = source.template GetVertexProperty<float>(kMask);
    if (!weights) {
        return false;
    }
    const size_t limit = std::min<size_t>(source.VerticesCount() / 32, 65536);
    for (auto v : source.Vertices()) {
        if ((v.Index() & 4095) == 0 && stop.stop_requested()) {
            return false;
        }
        if (weights[v] != 0) {
            candidates.push_back(v.Index());
            if (candidates.size() > limit) {
                return false;
            }
        }
    }
    if (edit == ChannelEdit::GROW || edit == ChannelEdit::SOFTEN) {
        const auto count = candidates.size();
        for (size_t i = 0; i < count; ++i) {
            for (auto n : source.Vertices(Vertex(candidates[i]))) {
                if (weights[n] == 0) {
                    candidates.push_back(n.Index());
                }
            }
            if (candidates.size() > limit * 4 || stop.stop_requested()) {
                return false;
            }
        }
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
    }
    return true;
}

/** @brief All reads come from source even when adjacent vertices share a property page. */
bool Mask(
    auto&                  target,
    const auto&            source,
    ChannelEdit            edit,
    int                    group,
    std::stop_token        stop,
    std::vector<uint32_t>* touched,
    const MaskRegion&      region) {
    const bool projected = edit == ChannelEdit::MASK_REGION || edit == ChannelEdit::UNMASK_REGION;
    const auto weights   = source.template GetVertexProperty<float>(kMask);
    const auto groups    = source.template GetFaceProperty<int>(kGroups);
    if (edit == ChannelEdit::GROUP_MASK) {
        if (!groups) {
            return false;
        }
        bool found = false;
        for (auto f : source.Faces()) {
            if (stop.stop_requested()) {
                return false;
            }
            if (groups[f] == group) {
                found = true;
                break;
            }
        }
        if (!found) {
            return false;
        }
    } else if (
        !weights && edit != ChannelEdit::INVERT_MASK && edit != ChannelEdit::BOUNDARY_MASK &&
        edit != ChannelEdit::MASK_REGION) {
        return false;
    }
    auto mask = target.template EnsureVertexProperty<float>(kMask, 0.f);
    if (!mask) {
        return false;
    }
    bool                  changed = false, nonzero = false;
    std::vector<uint32_t> candidates;
    const bool            sparse = SparseRegion(source, edit, candidates, stop);
    // Dense edits request one full tile refresh rather than growing an unbounded dirty list.
    constexpr size_t kSparseLimit = 65536;
    bool             dense        = false;
    const auto       apply        = [&](Vertex v) {
        float weight;
        if (projected) {
            const auto& point = source.GetPosition(v);
            if (!region({point[0], point[1], point[2]})) {
                nonzero |= weights && weights[v] > 0;
                return;
            }
            weight = edit == ChannelEdit::MASK_REGION ? 1.f : 0.f;
        } else {
            weight = edit == ChannelEdit::GROUP_MASK ? GroupWeight(source, v, groups, group)
                                                                  : Filter(source, v, weights, edit);
        }
        nonzero |= weight > 0;
        if (weight != (weights ? weights[v] : 0.f)) {
            mask.Set(v, weight);
            changed = true;
            if ((sparse || projected || edit == ChannelEdit::BOUNDARY_MASK) && touched && !dense) {
                if (touched->size() == kSparseLimit) {
                    dense = true;
                    touched->clear();
                } else {
                    touched->push_back(v.Index());
                }
            }
        }
    };
    if (sparse) {
        for (auto index : candidates) {
            if (stop.stop_requested()) {
                return false;
            }
            apply(Vertex(index));
        }
    } else {
        for (auto v : source.Vertices()) {
            if (stop.stop_requested()) {
                return false;
            }
            apply(v);
        }
    }
    if (!nonzero && changed) {
        target.RemoveVertexProperty(mask);
    }
    return changed;
}

/** @brief Blend the fill using the mask weight or its complement. */
bool Fill(auto& target, const auto& source, MaskMode mode, glm::vec3 color, std::stop_token stop) {
    const auto mask   = source.template GetVertexProperty<float>(kMask);
    const auto colors = source.template GetVertexProperty<glm::vec3>(kPaint);
    auto       output = target.template EnsureVertexProperty<glm::vec3>(kPaint, glm::vec3(1));
    if (!output) {
        return false;
    }
    bool changed = false;
    for (auto v : source.Vertices()) {
        if (stop.stop_requested()) {
            return false;
        }
        const float w      = mask ? mask[v] : 0.f;
        const float weight = mode == MaskMode::PROTECT   ? 1.f - w
                             : mode == MaskMode::INSIDE  ? w
                             : mode == MaskMode::OUTSIDE ? float(w <= 0)
                                                         : 1.f;
        if (weight <= 0) {
            continue;
        }
        const auto previous = colors ? colors[v] : glm::vec3(1);
        const auto next     = glm::mix(previous, color, weight);
        if (next != previous) {
            output.Set(v, next);
            changed = true;
        }
    }
    return changed;
}

template <class Mesh>
ChannelStatus Evaluate(
    const Mesh&            source,
    std::shared_ptr<Mesh>& result,
    ChannelEdit            edit,
    MaskMode               mode,
    glm::vec3              color,
    int                    group,
    std::stop_token        stop,
    const MaskRegion&      region,
    std::vector<uint32_t>* touched = nullptr) {
    if (stop.stop_requested()) {
        return ChannelStatus::CANCELLED;
    }
    if (edit < ChannelEdit::CLEAR_MASK || edit > ChannelEdit::UNMASK_REGION ||
        ((edit == ChannelEdit::MASK_REGION || edit == ChannelEdit::UNMASK_REGION) && !region) ||
        mode < MaskMode::PROTECT || mode > MaskMode::OUTSIDE || !source.FacesCount() ||
        ((edit == ChannelEdit::GROUP_MASK || edit == ChannelEdit::MASK_TO_GROUP) && group <= 0)) {
        return ChannelStatus::INVALID;
    }
    if (edit == ChannelEdit::FILL_COLOR) {
        for (int i = 0; i < 3; ++i) {
            if (!(color[i] >= 0 && color[i] <= 1)) {
                return ChannelStatus::INVALID;
            }
        }
    }
    if ((source.HasVertexProperty(kMask) && !source.template GetVertexProperty<float>(kMask)) ||
        (source.HasVertexProperty(kPaint) &&
         !source.template GetVertexProperty<glm::vec3>(kPaint)) ||
        (source.HasFaceProperty(kGroups) && !source.template GetFaceProperty<int>(kGroups))) {
        return ChannelStatus::INVALID;
    }
    auto target = source.MakeSnapshot();
    switch (edit) {
    case ChannelEdit::MASK_TO_GROUP: {
        const auto mask = source.template GetVertexProperty<float>(kMask);
        if (!mask) {
            return ChannelStatus::UNCHANGED;
        }
        auto labels = target->template EnsureFaceProperty<int>(kGroups, 0);
        if (!labels) {
            return ChannelStatus::INVALID;
        }
        bool changed = false;
        for (auto face : source.Faces()) {
            if (stop.stop_requested()) {
                return ChannelStatus::CANCELLED;
            }
            if (labels[face] == group) {
                continue;
            }
            double sum   = 0;
            size_t count = 0;
            for (auto vertex : source.Vertices(face)) {
                sum += mask[vertex];
                ++count;
            }
            if (count && sum * 2 >= count) {
                labels.Set(face, group);
                changed = true;
            }
        }
        if (!changed) {
            return ChannelStatus::UNCHANGED;
        }
        break;
    }
    case ChannelEdit::CLEAR_MASK: {
        auto mask = target->template GetVertexProperty<float>(kMask);
        if (!mask) {
            return ChannelStatus::UNCHANGED;
        }
        target->RemoveVertexProperty(mask);
        break;
    }
    case ChannelEdit::CLEAR_COLOR: {
        auto colors = target->template GetVertexProperty<glm::vec3>(kPaint);
        if (!colors) {
            return ChannelStatus::UNCHANGED;
        }
        target->RemoveVertexProperty(colors);
        break;
    }
    case ChannelEdit::CLEAR_GROUPS: {
        auto groups = target->template GetFaceProperty<int>(kGroups);
        if (!groups) {
            return ChannelStatus::UNCHANGED;
        }
        target->RemoveFaceProperty(groups);
        break;
    }
    case ChannelEdit::FILL_COLOR:
        if (!Fill(*target, source, mode, color, stop)) {
            return stop.stop_requested() ? ChannelStatus::CANCELLED : ChannelStatus::UNCHANGED;
        }
        break;
    default:
        if (!Mask(*target, source, edit, group, stop, touched, region)) {
            return stop.stop_requested() ? ChannelStatus::CANCELLED : ChannelStatus::UNCHANGED;
        }
    }
    if (stop.stop_requested()) {
        return ChannelStatus::CANCELLED;
    }
    result = std::move(target);
    return ChannelStatus::EDITED;
}

}

ChannelStatus EditChannel(
    const Surface::Mesh&            source,
    std::shared_ptr<Surface::Mesh>& result,
    ChannelEdit                     edit,
    MaskMode                        mode,
    glm::vec3                       color,
    int                             group,
    std::stop_token                 stop,
    const MaskRegion&               region) {
    if (stop.stop_requested()) {
        return ChannelStatus::CANCELLED;
    }
    if (!source.IsManifoldSurface()) {
        return ChannelStatus::INVALID;
    }
    return Evaluate(source, result, edit, mode, color, group, stop, region);
}

ChannelStatus Session::ApplyChannel(
    ChannelEdit            edit,
    glm::vec3              color,
    int                    group,
    std::stop_token        stop,
    std::vector<uint32_t>* touched,
    const MaskRegion&      region) {
    if (touched) {
        touched->clear();
    }
    if (brush_ || !IsCurrent()) {
        return ChannelStatus::INVALID;
    }
    std::vector<uint32_t> dirty;
    if (native_) {
        std::shared_ptr<Detail::SculptMesh> revision;
        const auto                          status = Evaluate(
            *native_,
            revision,
            edit,
            mask_mode_,
            color,
            group,
            stop,
            region,
            touched ? &dirty : nullptr);
        if (stop.stop_requested()) {
            return ChannelStatus::CANCELLED;
        }
        if (status == ChannelStatus::EDITED) {
            CommitGeometry(revision, mask_mode_);
            if (touched) {
                *touched = std::move(dirty);
            }
        }
        return status;
    }
    std::shared_ptr<Surface::Mesh> next;
    const auto                     status = Evaluate(
        *current_, next, edit, mask_mode_, color, group, stop, region, touched ? &dirty : nullptr);
    if (stop.stop_requested()) {
        return ChannelStatus::CANCELLED;
    }
    if (status != ChannelStatus::EDITED) {
        return status;
    }
    if (!Publish(next, false)) {
        return ChannelStatus::INVALID;
    }
    if (touched) {
        *touched = std::move(dirty);
    }
    return ChannelStatus::EDITED;
}
}
