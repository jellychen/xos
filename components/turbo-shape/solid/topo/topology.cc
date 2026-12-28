/**
 * @file topology.cc
 * @brief Walks oriented regions and builds contiguous per-edge use ranges.
 * @details C++20 adaptation of SolidCraft kernel-api topology and NVIDIA USD BRep v1.0.1. See
 * solid/NOTICE.
 */

#include "topology.h"

#include <algorithm>
#include <map>
#include <numeric>
#include <unordered_set>

namespace XOS::TS::Solid {

namespace {
using Id    = HeldTopology::Id;
using Error = TopologyError;
using Index = Topology::Index;
using Key   = std::pair<std::size_t, std::optional<Id>>;

/**
 * @brief Identifies repeated shell descriptions by kind and their least native member.
 * @param shell Shell as seen from one region.
 * @return The least face identifier takes precedence over wires, even where wire ids are smaller.
 */
Key ShellKey(const HeldTopology::Shell& shell) {
    if (const auto vertex = std::get_if<Id>(&shell)) {
        return {2, *vertex};
    }
    const auto faces = std::get_if<FaceShell<Id>>(&shell);
    if (faces && !faces->faces_.empty()) {
        return {0, std::min_element(faces->faces_.begin(), faces->faces_.end())->first};
    }
    const auto& wires = faces ? faces->wires_ : std::get<1>(shell);
    if (wires.empty()) {
        return {shell.index(), std::nullopt};
    }
    return {shell.index(), *std::min_element(wires.begin(), wires.end())};
}
}

/**
 * @brief Returns only completely constructed topology.
 * @param input Borrowed handle tables.
 * @param error Optional first error.
 * @return A complete snapshot on success.
 */
std::optional<Topology> Topology::Canonical(const HeldTopology& input, TopologyError* error) {
    Topology   result;
    const auto status = result.Build(input);
    if (error) {
        *error = status;
    }
    if (status != Error::SUCCESS) {
        return {};
    }
    return result;
}

/**
 * @brief Resolves ids in the reference order, preserving stored positions on reverse walks.
 * @param input Native shell descriptions.
 * @return Status of the first unsuccessful traversal stage.
 */
TopologyError Topology::Build(const HeldTopology& input) {
    using Loops = std::vector<HeldTopology::Loop>;
    std::unordered_map<Id, const Loops*>      faceTable;
    std::unordered_map<Id, std::array<Id, 2>> edgeTable;
    faceTable.reserve(input.faces_.size());
    std::size_t loopCount = 0;
    for (const auto& [id, loops] : input.faces_) {
        loopCount += loops.size();
        if (!faceTable.emplace(id, &loops).second) {
            return Error::DUPLICATE_FACE;
        }
    }
    /*
     * The native planar builders store the endpoints directly at the edge id.
     */
    std::size_t ordered = 0;
    while (ordered < input.edges_.size() && input.edges_[ordered].first == ordered) {
        ++ordered;
    }
    const bool dense = ordered == input.edges_.size();
    if (!dense) {
        edgeTable.reserve(input.edges_.size());
        for (const auto& [id, vertices] : input.edges_) {
            if (!edgeTable.emplace(id, vertices).second) {
                return Error::DUPLICATE_EDGE;
            }
        }
    }

    faces_.Reserve(faceTable.size());
    edges_.Reserve(input.edges_.size());
    std::vector<std::pair<const Loops*, bool>> walk;
    walk.reserve(faceTable.size());
    for (const auto& region : input.regions_) {
        for (const auto& shell : region.shells_) {
            const auto surface = std::get_if<FaceShell<Id>>(&shell);
            if (!surface) {
                continue;
            }
            for (const auto& [id, forward] : surface->faces_) {
                const auto it = faceTable.find(id);
                if (it == faceTable.end()) {
                    return Error::MISSING_FACE;
                }
                if (!faces_.Meet(id)) {
                    return Error::INDEX_LIMIT;
                }
                if (walk.size() < faces_.Ids().size()) {
                    walk.emplace_back(it->second, !forward);
                }
            }
        }
    }
    if (walk.size() != faceTable.size()) {
        return Error::UNUSED_FACE;
    }

    /*
     * Assign edges round the first oriented use of each face. Keep loop storage unchanged.
     */
    loops_.reserve(loopCount);
    loop_offsets_.reserve(walk.size() + 1);
    loop_offsets_.push_back(0);
    use_offsets_.reserve(input.edges_.size() + 1);
    use_offsets_.push_back(0);
    for (std::size_t f = 0; f < walk.size(); ++f) {
        const auto& rings = *walk[f].first;
        if (!rings.empty() && rings.size() - 1 > UINT32_MAX) {
            return Error::INDEX_LIMIT;
        }
        for (const auto& ring : rings) {
            if (std::holds_alternative<Id>(ring)) {
                loops_.emplace_back(Index{});
                ++places_;
                continue;
            }
            const auto& list = std::get<0>(ring);
            if (!list.empty() && list.size() - 1 > UINT32_MAX) {
                return Error::INDEX_LIMIT;
            }
            auto& numbered = std::get<0>(loops_.emplace_back());
            numbered.resize(list.size());
            for (std::size_t j = 0; j < list.size(); ++j) {
                const auto p             = walk[f].second ? list.size() - 1 - j : j;
                const auto [id, forward] = list[p];
                const auto edge          = edges_.Meet(id);
                if (!edge) {
                    return Error::INDEX_LIMIT;
                }
                const auto e = *edge;
                if (use_offsets_.size() == std::size_t(e) + 1) {
                    use_offsets_.push_back(0);
                }
                ++use_offsets_[std::size_t(e) + 1];
                numbered[p] = {e, forward};
            }
            places_ += list.size();
        }
        loop_offsets_.push_back(loops_.size());
    }
    for (const auto& region : input.regions_) {
        for (const auto& shell : region.shells_) {
            if (std::holds_alternative<Id>(shell)) {
                continue;
            }
            const auto face = std::get_if<FaceShell<Id>>(&shell);
            for (Id e : face ? face->wires_ : std::get<1>(shell)) {
                if (!edges_.Meet(e)) {
                    return Error::INDEX_LIMIT;
                }
            }
        }
    }

    /*
     * Vertices first appear on edge endpoints, then on pole loops, then as lone shells.
     */
    endpoints_.reserve(edges_.Ids().size());
    vertices_.Reserve(edges_.Ids().size());
    for (Id e : edges_.Ids()) {
        std::array<Id, 2> pair;
        if (dense) {
            if (e >= input.edges_.size()) {
                return Error::MISSING_EDGE;
            }
            pair = input.edges_[e].second;
        } else {
            const auto it = edgeTable.find(e);
            if (it == edgeTable.end()) {
                return Error::MISSING_EDGE;
            }
            pair = it->second;
        }
        const auto [a, b] = pair;
        const auto start = vertices_.Meet(a), end = vertices_.Meet(b);
        if (!start || !end) {
            return Error::INDEX_LIMIT;
        }
        endpoints_.push_back({*start, *end});
    }
    if (endpoints_.size() != input.edges_.size()) {
        return Error::UNUSED_EDGE;
    }
    std::size_t index = 0;
    for (const auto& face : walk) {
        for (const auto& ring : *face.first) {
            if (const auto v = std::get_if<Id>(&ring)) {
                const auto pole = vertices_.Meet(*v);
                if (!pole) {
                    return Error::INDEX_LIMIT;
                }
                loops_[index] = *pole;
            }
            ++index;
        }
    }
    for (const auto& region : input.regions_) {
        for (const auto& shell : region.shells_) {
            if (const auto v = std::get_if<Id>(&shell); v && !vertices_.Meet(*v)) {
                return Error::INDEX_LIMIT;
            }
        }
    }
    if (!BuildShells(input)) {
        return Error::INDEX_LIMIT;
    }

    /*
     * Wires have empty ranges. Fill from the end in reverse order to avoid a second offset table.
     */
    use_offsets_.resize(endpoints_.size() + 1);
    std::partial_sum(use_offsets_.begin(), use_offsets_.end(), use_offsets_.begin());
    uses_.resize(use_offsets_.back());
    for (auto f = walk.size(); f-- > 0;) {
        const auto rings = *FaceLoops(f);
        for (auto l = rings.size(); l-- > 0;) {
            if (const auto list = std::get_if<0>(&rings[l])) {
                for (auto j = list->size(); j-- > 0;) {
                    const auto p = walk[f].second ? list->size() - 1 - j : j;
                    const auto e = (*list)[p].first;
                    uses_[--use_offsets_[std::size_t(e) + 1]] = glm::uvec3(f, l, p);
                }
            }
        }
    }
    std::shift_left(use_offsets_.begin(), use_offsets_.end(), 1);
    use_offsets_.back() = uses_.size();
    return Error::SUCCESS;
}

/**
 * @brief Maps repeated shell uses to the first stored description.
 * @param input Resolved topology.
 * @return True if all distinct shells fit the canonical index type.
 */
bool Topology::BuildShells(const HeldTopology& input) {
    std::map<Key, Index> known;
    regions_.reserve(input.regions_.size());
    for (const auto& region : input.regions_) {
        material_ += !regions_.empty() && !region.void_;
        auto& out = regions_.emplace_back();
        out.void_ = region.void_;
        out.shells_.reserve(region.shells_.size());
        for (const auto& shell : region.shells_) {
            const auto [it, first] = known.try_emplace(ShellKey(shell), Index(shells_.size()));
            out.shells_.push_back(it->second);
            if (!first) {
                continue;
            }
            if (shells_.size() > UINT32_MAX) {
                return false;
            }
            if (const auto lone = std::get_if<Id>(&shell)) {
                shells_.emplace_back(*vertices_.Index(*lone));
                continue;
            }
            const auto         face  = std::get_if<FaceShell<Id>>(&shell);
            const auto&        wires = face ? face->wires_ : std::get<1>(shell);
            std::vector<Index> numbered;
            numbered.reserve(wires.size());
            for (Id wire : wires) {
                numbered.push_back(*edges_.Index(wire));
            }
            if (face) {
                auto& target = std::get<0>(shells_.emplace_back());
                target.faces_.reserve(face->faces_.size());
                for (const auto& [f, forward] : face->faces_) {
                    target.faces_.emplace_back(*faces_.Index(f), forward);
                }
                target.wires_ = std::move(numbered);
                ++face_shells_;
            } else {
                shells_.emplace_back(std::move(numbered));
            }
        }
    }
    return true;
}

/**
 * @brief Marks every bounded outer shell, including those of cavities.
 * @return Unmarked shells that contain faces.
 */
std::vector<Index> Topology::OpenFaceShells() const {
    std::vector<unsigned char> outer(shells_.size());
    for (std::size_t i = 1; i < regions_.size(); ++i) {
        if (!regions_[i].shells_.empty()) {
            outer[regions_[i].shells_.front()] = 1;
        }
    }
    std::vector<Index> open;
    for (std::size_t s = 0; s < shells_.size(); ++s) {
        if (!outer[s] && std::holds_alternative<FaceShell<Index>>(shells_[s])) {
            open.push_back(Index(s));
        }
    }
    return open;
}

/**
 * @brief Applies the SmBrep single oriented shell and loop-edge counts.
 * @details A two-sided record shares a shell between its regions. Each loop use stands for two
 * edgeuses.
 * @return Whether one sheet shell owns only lamina and manifold edges.
 */
bool Topology::IsSheet() const noexcept {
    if (regions_.size() != 1 || shells_.size() != 1 || face_shells_ != 1 || endpoints_.empty() ||
        !std::get<0>(shells_.front()).wires_.empty()) {
        return false;
    }
    for (std::size_t i = 0; i < endpoints_.size(); ++i) {
        const auto n = use_offsets_[i + 1] - use_offsets_[i];
        if (n != 1 && n != 2) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Reads a face's contiguous loop range.
 * @param face Canonical face index.
 * @return Loops or no value for an invalid face.
 */
std::optional<std::span<const Topology::Loop>> Topology::FaceLoops(
    std::size_t face) const noexcept {
    if (face >= faces_.Ids().size()) {
        return {};
    }
    return std::span(loops_).subspan(
        loop_offsets_[face], loop_offsets_[face + 1] - loop_offsets_[face]);
}

/**
 * @brief Preserves first occurrences while suppressing seam duplicates.
 * @param face Canonical face index.
 * @return Distinct edges in traversal order or no value past the faces.
 */
std::optional<std::vector<Index>> Topology::FaceEdges(std::size_t face) const {
    const auto loops = FaceLoops(face);
    if (!loops) {
        return {};
    }
    std::vector<Index>        edges;
    std::unordered_set<Index> seen;
    for (const auto& ring : *loops) {
        if (const auto list = std::get_if<0>(&ring)) {
            for (const auto& item : *list) {
                if (seen.emplace(item.first).second) {
                    edges.push_back(item.first);
                }
            }
        }
    }
    return edges;
}

/**
 * @brief Finds adjacent faces across seams, holes and shared edges.
 * @param face Canonical face index.
 * @return Sorted neighbours excluding the requested face.
 */
std::vector<Index> Topology::FaceNeighbours(std::size_t face) const {
    std::vector<Index> result;
    const auto         rings = FaceLoops(face);
    if (!rings) {
        return result;
    }
    for (const auto& ring : *rings) {
        if (const auto list = std::get_if<0>(&ring)) {
            for (const auto& item : *list) {
                const auto uses = *EdgeUses(item.first);
                for (const auto& use : uses) {
                    if (use.x != face) {
                        result.push_back(use.x);
                    }
                }
            }
        }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

/**
 * @brief Reads canonical endpoint indices.
 * @param edge Canonical edge index.
 * @return Ordered pair or no result beyond the table.
 */
std::optional<std::array<Index, 2>> Topology::EdgeVertices(std::size_t edge) const noexcept {
    if (edge >= endpoints_.size()) {
        return {};
    }
    return endpoints_[edge];
}

/**
 * @brief Accesses a contiguous range, including an empty range for a wire.
 * @param edge Canonical edge index.
 * @return Traversal-ordered uses or no result outside the table.
 */
std::optional<std::span<const glm::uvec3>> Topology::EdgeUses(std::size_t edge) const noexcept {
    if (edge >= endpoints_.size()) {
        return {};
    }
    return std::span(uses_).subspan(
        use_offsets_[edge], use_offsets_[edge + 1] - use_offsets_[edge]);
}

/**
 * @brief Returns the incident faces when exactly two uses exist.
 * @param edge Canonical edge index.
 * @return Both faces, which coincide on a seam.
 */
std::optional<std::array<Index, 2>> Topology::EdgeFacePair(std::size_t edge) const noexcept {
    const auto uses = EdgeUses(edge);
    if (!uses || uses->size() != 2) {
        return {};
    }
    return std::array{uses->front().x, uses->back().x};
}

/**
 * @brief Keeps the first use of each face in canonical traversal order.
 * @param edge Canonical edge index.
 * @return Unique face indices.
 */
std::vector<Index> Topology::EdgeFaces(std::size_t edge) const {
    std::vector<Index> result;
    if (const auto uses = EdgeUses(edge)) {
        /*
         * In a retained radial cycle the two sides of a seam need not be consecutive.
         */
        std::unordered_set<Index> seen;
        for (const auto& use : *uses) {
            if (uses->size() <= 2 ? result.empty() || result.back() != use.x
                                  : seen.insert(use.x).second) {
                result.push_back(use.x);
            }
        }
    }
    return result;
}

}
