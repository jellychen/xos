/**
 * @file imprint.cc
 * @brief Tracks edge fragments through the shared vertex numbers of planar imprints.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "imprint.h"

#include <algorithm>
#include <limits>
#include <unordered_map>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Combines the two stable endpoint ids independent of edge orientation.
 * @param a First vertex.
 * @param b Second vertex.
 * @return Undirected edge key.
 */
std::uint64_t Key(std::uint32_t a, std::uint32_t b) noexcept {
    return (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
}

}

/**
 * @brief Propagates original face numbers and edge fragments without geometric matching.
 * @param record Accumulated history of the accepted cuts.
 * @param before Input to this plane.
 * @param after New validated boundary.
 * @param offsets Half-open output range for each face.
 * @param cut Split vertex for each crossed edge, otherwise the invalid sentinel.
 * @return True when every inherited fragment has exactly one successor.
 */
bool TraceImprint(
    SplitRecord&                 record,
    const Boundary&              before,
    const Boundary&              after,
    std::span<const std::size_t> offsets,
    const PlaneCut&              cut) {
    const bool first = record.faces_.empty();
    if (offsets.size() != before.faces_.size() + 1 || offsets.back() != after.faces_.size() ||
        cut.crossing_.size() != before.edges_.size() ||
        (!first && (record.faces_.size() != before.faces_.size() ||
                    record.edges_.size() != before.edges_.size()))) {
        return false;
    }

    /*
     * A later plane may split an earlier fragment. Keep its original parent
     * and never turn a previously split face back into a kept one.
     */
    std::vector<FaceTrace> faces;
    faces.reserve(after.faces_.size());
    for (std::size_t i = 0; i < before.faces_.size(); ++i) {
        auto       origin = first ? FaceTrace{i, false} : record.faces_[i];
        const auto count  = offsets[i + 1] - offsets[i];
        origin.split_ |= count > 1;
        faces.insert(faces.end(), count, origin);
    }

    /*
     * FromFaces retains the input vertex order. A seam that is split later
     * still has no original edge. Track only descendants of source edges.
     */
    std::unordered_map<std::uint64_t, std::size_t> fragments;
    fragments.reserve(after.edges_.size());
    for (std::size_t i = 0; i < before.edges_.size(); ++i) {
        if (!first && !record.edges_[i]) {
            continue;
        }
        const auto original = first ? i : *record.edges_[i];
        const auto pair     = before.edges_[i];
        const auto a = before.uses_[pair.x].vertex_, b = before.uses_[pair.y].vertex_;
        const auto cross = cut.crossing_[i];
        if (cross == std::numeric_limits<std::uint32_t>::max()) {
            if (!fragments.emplace(Key(a, b), original).second) {
                return false;
            }
        } else if (
            !fragments.emplace(Key(a, cross), original).second ||
            !fragments.emplace(Key(cross, b), original).second) {
            return false;
        }
    }

    std::vector<std::optional<std::size_t>> edges(after.edges_.size());
    for (std::size_t i = 0; i < after.edges_.size(); ++i) {
        const auto  pair  = after.edges_[i];
        const auto& a     = after.uses_[pair.x];
        const auto& b     = after.uses_[pair.y];
        const auto  it    = fragments.find(Key(a.vertex_, b.vertex_));
        const auto  left  = faces[after.loops_[a.loop_].face_].source_;
        const auto  right = faces[after.loops_[b.loop_].face_].source_;
        if (it == fragments.end()) {
            if (left != right) {
                return false;
            }
            continue;
        }
        if (left == right) {
            return false;
        }
        edges[i] = it->second;
        fragments.erase(it);
    }
    if (!fragments.empty()) {
        return false;
    }
    record.faces_ = std::move(faces);
    record.edges_ = std::move(edges);
    return true;
}

}
