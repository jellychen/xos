/**
 * @file assembly-history.cc
 * @brief Builds exact face and edge histories for an assembled single shell.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#include "assembly-history.h"

#include "assembled-body.h"
#include "body-assembly.h"

#include <algorithm>
#include <map>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Checks an origin against the one input operand.
 * @param origin Input entity, profile segment or sweep end.
 * @param source Unmodified input incidence.
 * @return True when the indicated entity can exist.
 */
bool ValidOrigin(AssemblyOrigin origin, const Boundary& source) {
    using Kind = AssemblyOrigin::Kind;
    switch (origin.kind_) {
    case Kind::FACE:
    case Kind::OFFSET:  return origin.index_ < source.faces_.size();
    case Kind::EDGE:    return origin.index_ < source.edges_.size();
    case Kind::CAP:     return origin.index_ < 2;
    case Kind::PROFILE: return true;
    }
    return false;
}

/**
 * @brief Removes repeated origins and imposes their natural order.
 * @param values Edge roots or the origins on one side of a new meeting.
 */
template <class T>
void Canonical(std::vector<T>& values) {
    std::ranges::sort(values);
    values.erase(std::unique(values.begin(), values.end()), values.end());
}

/**
 * @brief Produces ordered meeting sides only for nonempty disjoint origin lists.
 * @param edge Output edge receiving its meeting.
 * @param faces Result face histories indexed by canonical face.
 */
void Meeting(AssemblyEdgeHistory& edge, const std::vector<AssemblyFaceHistory>& faces) {
    const auto& a = faces[edge.faces_.x].origins_;
    const auto& b = faces[edge.faces_.y].origins_;
    if (a.empty() || b.empty()) {
        return;
    }
    auto left = a, right = b;
    Canonical(left);
    Canonical(right);
    for (const auto& origin : left) {
        if (std::ranges::binary_search(right, origin)) {
            return;
        }
    }
    if (right < left) {
        left.swap(right);
    }
    edge.meeting_ = {std::move(left), std::move(right)};
}

}

/**
 * @brief Remaps surviving faces and records inherited edges ahead of inferred meetings.
 * @param assembly Edited input topology.
 * @param from Original operand.
 * @param faces Provenance descriptors with removed slots omitted.
 * @param result Inspected, canonical shell and maps.
 * @return No history for out-of-range sources, keeping the checked geometry independently.
 */
std::optional<AssemblyHistory> TraceAssembly(
    const BodyAssembly&                  assembly,
    const HeldBody&                      from,
    std::span<const AssemblyFaceHistory> faces,
    const AssembledBody&                 result) {
    using Change           = AssemblyFaceHistory::Change;
    const auto&     source = from.Native().Shell();
    const auto&     shell  = result.body_.Native().Shell();
    AssemblyHistory history;
    history.faces_.resize(shell.faces_.size());
    std::map<AssemblyOrigin, std::size_t> counts;
    for (const auto target : result.faces_) {
        if (!target) {
            continue;
        }
        const auto& entry = faces.front();
        if (entry.change_ > Change::GENERATED) {
            return {};
        }
        for (const auto origin : entry.origins_) {
            if (!ValidOrigin(origin, source)) {
                return {};
            }
            ++counts[origin];
        }
        history.faces_[*target] = entry;
        faces                   = faces.subspan(1);
    }
    for (auto& face : history.faces_) {
        if ((face.change_ == Change::KEPT || face.change_ == Change::MODIFIED) &&
            face.origins_.size() == 1 && counts[face.origins_.front()] > 1) {
            face.change_ = Change::SPLIT;
        }
    }

    history.edges_.reserve(result.edges_.size());
    for (const auto id : result.edges_) {
        const auto pair = shell.edges_[history.edges_.size()];
        auto&      edge = history.edges_.emplace_back();
        edge.faces_     = {
            shell.loops_[shell.uses_[pair.x].loop_].face_,
            shell.loops_[shell.uses_[pair.y].loop_].face_};
        if (edge.faces_.x > edge.faces_.y) {
            std::swap(edge.faces_.x, edge.faces_.y);
        }

        const auto& original = assembly.edges_[id];
        if (original.source_) {
            edge.pieces_.push_back(*original.source_);
        } else if (!original.pieces_.empty()) {
            edge.pieces_ = original.pieces_;
            Canonical(edge.pieces_);
        } else {
            Meeting(edge, history.faces_);
        }
        if (!edge.pieces_.empty() && edge.pieces_.back() >= source.edges_.size()) {
            return {};
        }
    }
    return history;
}

}
