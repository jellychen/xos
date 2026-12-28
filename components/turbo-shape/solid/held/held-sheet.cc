/**
 * @file held-sheet.cc
 * @brief Rebuilds connected face shells and audits the exposed vertex fans.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#include "held-sheet.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Index = std::uint32_t;
using Id    = HeldTopology::Id;

/**
 * @brief Traversal flags stored alongside each source identifier.
 */
struct Visit {
    /**
     * @brief Orientation relative to the source.
     */
    bool flip_;
    /**
     * @brief Whether the face is already in a connected component.
     */
    bool seen_ = false;
};

using FaceSet  = std::unordered_map<Index, Visit>;
using Frontier = std::unordered_map<Index, std::pair<Index, bool>>;

/**
 * @brief Recovers each face loop in the natural surface sense, independently of the displayed side.
 * @param body Source solid.
 * @param face Native face index.
 * @param forward True when the source loop already follows the surface.
 * @param record Output topology in source identifiers.
 */
void AppendLoops(const Body& body, Index face, bool forward, HeldTopology& record) {
    const auto& shell = body.Shell();
    auto&       loops = record.faces_.emplace_back(face, std::vector<HeldTopology::Loop>{}).second;
    loops.reserve(shell.faces_[face].size_);
    for (const auto& ring : body.FaceLoops(face)) {
        auto& edges = std::get<0>(loops.emplace_back(std::in_place_index<0>, ring.size_));
        for (Index i = 0; i < ring.size_; ++i) {
            const auto use                          = ring.first_ + i;
            const auto edge                         = shell.uses_[use].edge_;
            const bool primary                      = shell.edges_[edge].x == use;
            edges[forward ? i : ring.size_ - 1 - i] = {edge, primary == forward};
        }
    }
}

/**
 * @brief Collects one edge-connected component, omitting edges and vertices orphaned by deletion.
 * @param body Immutable owner.
 * @param seed First unvisited face.
 * @param selection Requested source faces and their reversal flags.
 * @param frontier One outgoing free use per boundary vertex.
 * @param record Incidence under construction.
 * @return False on opposing face senses or more than one retained fan at a vertex.
 */
bool Collect(
    const Body&   body,
    Index         seed,
    FaceSet&      selection,
    Frontier&     frontier,
    HeldTopology& record) {
    const auto&        shell = body.Shell();
    FaceShell<Id>      component;
    std::vector<Index> queue{seed};
    selection.at(seed).seen_ = true;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto face    = queue[i];
        const bool flip    = selection.at(face).flip_;
        const bool forward = !shell.geometry_ || !shell.geometry_->reversed_[face];
        component.faces_.emplace_back(face, forward != flip);
        AppendLoops(body, face, forward, record);

        for (const auto& ring : body.FaceLoops(face)) {
            for (Index j = 0; j < ring.size_; ++j) {
                const auto  use      = ring.first_ + j;
                const auto& side     = shell.uses_[use];
                const auto& mate     = shell.uses_[side.twin_];
                const auto  adjacent = shell.loops_[mate.loop_].face_;
                const auto  found    = selection.find(adjacent);
                if (found != selection.end()) {
                    if (found->second.flip_ != flip) {
                        return false;
                    }
                    if (!std::exchange(found->second.seen_, true)) {
                        queue.push_back(adjacent);
                    }
                    if (shell.edges_[side.edge_].x != use) {
                        continue;
                    }
                } else {
                    /*
                     * The source has a single cyclic fan at each vertex. Every retained
                     * run in that fan contributes one outgoing free edge. A second run
                     * would produce a pinch, even between otherwise separate shells.
                     */
                    const auto start = flip ? mate.vertex_ : side.vertex_;
                    if (!frontier
                             .try_emplace(start, use, (shell.edges_[side.edge_].x == use) != flip)
                             .second) {
                        return false;
                    }
                }
                const auto ends = *body.EdgeVertices(side.edge_);
                record.edges_.emplace_back(side.edge_, std::array<Id, 2>{ends.x, ends.y});
            }
        }
    }
    record.regions_.front().shells_.emplace_back(std::move(component));
    return true;
}

/**
 * @brief Consumes every free use once and verifies that the resulting cycles are vertex disjoint.
 * @param shell Source shell.
 * @param topology Compact incidence.
 * @param frontier Remaining free uses by directed start vertex.
 * @param rims Output cycles ordered by the first numbered edge.
 * @return True if no boundary ends, repeats a vertex or leaves a dangling edge.
 */
bool Trace(
    const Boundary&              shell,
    const Topology&              topology,
    Frontier&                    frontier,
    std::vector<HeldSheet::Rim>& rims) {
    for (const auto edge : topology.Edges().Ids()) {
        if (frontier.empty()) {
            break;
        }
        const auto pair = shell.edges_[edge];
        for (const auto start : {shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_}) {
            auto it = frontier.find(start);
            if (it == frontier.end() || shell.uses_[it->second.first].edge_ != edge) {
                continue;
            }
            auto& rim = rims.emplace_back();
            for (;;) {
                const auto& use   = shell.uses_[it->second.first];
                const auto  local = topology.Edges().Index(use.edge_);
                const auto  ends  = shell.edges_[use.edge_];
                const auto  a = shell.uses_[ends.x].vertex_, b = shell.uses_[ends.y].vertex_;
                if (!local || (it->first != a && it->first != b)) {
                    return false;
                }
                const bool forward = it->second.second;
                rim.emplace_back(*local, forward);
                frontier.erase(it);
                const auto next = forward ? b : a;
                if (next == start) {
                    break;
                }
                it = frontier.find(next);
                if (it == frontier.end()) {
                    return false;
                }
            }
        }
    }
    return frontier.empty();
}
}

/**
 * @brief Keeps only faces in the selection, sharing the original geometry and preserving trim
 * directions.
 * @param source Checked parent snapshot.
 * @param faces Unique native identifiers and relative orientation changes.
 * @return Locally numbered sheet or no result on a nonmanifold selection.
 */
std::optional<HeldSheet> HeldSheet::Build(
    const HeldBody&                         source,
    std::span<const std::pair<Index, bool>> faces) {
    const auto& body = source.Native();
    if (!body || faces.empty() || faces.size() > body.Shell().faces_.size()) {
        return {};
    }
    FaceSet selection;
    selection.reserve(faces.size());
    for (const auto& [face, flip] : faces) {
        if (face >= body.Shell().faces_.size() || !selection.emplace(face, Visit{flip}).second) {
            return {};
        }
    }

    HeldTopology record;
    record.regions_.resize(1);
    record.faces_.reserve(faces.size());
    Frontier frontier;
    for (const auto& pick : faces) {
        if (!selection.at(pick.first).seen_ &&
            !Collect(body, pick.first, selection, frontier, record)) {
            return {};
        }
    }
    if (frontier.empty()) {
        if (faces.size() != body.Shell().faces_.size()) {
            return {};
        }
        record.regions_.reserve(1 + record.regions_.front().shells_.size());
        for (const auto& component : record.regions_.front().shells_) {
            HeldTopology::Region region;
            region.shells_.push_back(component);
            record.regions_.push_back(std::move(region));
        }
    }

    auto      topology = Topology::Canonical(record);
    HeldSheet result(source);
    if (!topology || !topology->CheckStructure() ||
        !Trace(body.Shell(), *topology, frontier, result.rims_)) {
        return {};
    }
    result.reversed_.reserve(faces.size());
    for (const auto face : topology->Faces().Ids()) {
        result.reversed_.push_back(selection.at(Index(face)).flip_);
    }
    result.topology_ = std::move(*topology);
    return result;
}

/**
 * @brief Exchanges oriented uses while keeping the natural curves, UVs and identifiers.
 * @param faces Local selection or all components when empty.
 * @return New oriented snapshot or no value when two adjacent faces would disagree.
 */
std::optional<HeldSheet> HeldSheet::Flip(std::span<const std::size_t> faces) const {
    if (reversed_.empty() || !source_.Native()) {
        return {};
    }
    std::vector<unsigned char> selected;
    if (!faces.empty()) {
        selected.resize(reversed_.size());
        for (auto id : faces) {
            if (id >= selected.size()) {
                return {};
            }
            selected[id] = 1;
        }
        for (const auto& shell : topology_.Shells()) {
            const auto& members = std::get<0>(shell).faces_;
            const auto  sense   = selected[members.front().first];
            for (const auto& member : members) {
                if (selected[member.first] != sense) {
                    return {};
                }
            }
        }
    }

    /*
     * Each component is connected by interior edges. Changing a complete
     * component preserves every opposite pair and reverses each free loop.
     * Natural trim records and the lookup maps stay in the original order.
     */
    HeldSheet result = *this;
    for (auto& shell : result.topology_.shells_) {
        auto& members = std::get<0>(shell).faces_;
        if (!selected.empty() && !selected[members.front().first]) {
            continue;
        }
        for (auto& [face, forward] : members) {
            forward = !forward;
            result.reversed_[face] ^= 1;
        }
    }
    for (auto& rim : result.rims_) {
        if (!selected.empty() && !selected[topology_.EdgeUses(rim.front().first)->front().x]) {
            continue;
        }
        std::ranges::reverse(rim);
        for (auto& use : rim) {
            use.second = !use.second;
        }
    }
    return result;
}

/**
 * @brief Reads the relative side of a local face.
 * @param face Local index.
 * @return Reversal bit or no value outside the selection.
 */
std::optional<bool> HeldSheet::Reversed(std::size_t face) const noexcept {
    if (face >= reversed_.size()) {
        return {};
    }
    return reversed_[face] != 0;
}

/**
 * @brief Resolves a face against the retained source snapshot.
 * @param face Local index.
 * @return Exact support in the original UV chart or no value.
 */
std::optional<FaceExact> HeldSheet::ExactFace(std::size_t face) const {
    const auto ids = topology_.Faces().Ids();
    if (face >= ids.size()) {
        return {};
    }
    return source_.Native().ExactFace(ids[face]);
}

/**
 * @brief Resolves an edge through the original identifier table.
 * @param edge Local index.
 * @return Exact spatial curve with its source direction or no value.
 */
std::optional<HeldCurve> HeldSheet::EdgeCurve(std::size_t edge) const noexcept {
    const auto ids = topology_.Edges().Ids();
    if (edge >= ids.size()) {
        return {};
    }
    return source_.Native().EdgeCurve(ids[edge]);
}

/**
 * @brief Returns a solid only after verifying full outward coverage and source integrity.
 * @return Original held solid on success.
 */
std::optional<HeldBody> HeldSheet::ClosedBody() const {
    if (!rims_.empty() || !source_.Native() ||
        topology_.Faces().Ids().size() != source_.Native().Shell().faces_.size() ||
        std::ranges::find(reversed_, 1) != reversed_.end() || !source_.Native().Check()) {
        return {};
    }
    return source_;
}

}
