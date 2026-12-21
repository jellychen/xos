/**
 * @file parts.cc
 * @brief Extracts material groups with nested cavities and stable source correspondence.
 * @details C++20 adaptation of SolidCore cad-values brep/part.rs. See solid/NOTICE.
 */

#include "topology.h"

#include <algorithm>

namespace XOS::TS::Solid {

/**
 * @brief Resolves material ordinals and restores only cavities belonging to selected material.
 * @param groups Lists of zero-based material ordinals, each defining an independent part.
 * @return All parts in input order, or no value on the first invalid group.
 */
std::optional<std::vector<Topology>> Topology::Parts(
    std::span<const std::vector<std::size_t>> groups) const {
    /*
     * Index both sides of each closed shell once for all selections. Zero denotes
     * the unbounded region or an open shell without an enclosed region.
     */
    std::vector<std::size_t> encloses(shells_.size()), around(shells_.size()), material;
    material.reserve(material_);
    for (std::size_t r = 0; r < regions_.size(); ++r) {
        const auto& region = regions_[r];
        if (r && !region.void_) {
            material.push_back(r);
        }
        for (std::size_t i = 0; i < region.shells_.size(); ++i) {
            (r && !i ? encloses : around)[region.shells_[i]] = r;
        }
    }

    /*
     * A missing container maps to the new exterior. Clear only touched entries between
     * groups so separating thousands of independent lumps stays linear.
     */
    std::vector<std::size_t> container(regions_.size()), changed;
    std::vector<Topology>    result;
    result.reserve(groups.size());
    for (const auto& group : groups) {
        if (group.empty()) {
            return {};
        }
        std::vector<Region> selected(1);
        selected.reserve(group.size() + 1);
        for (auto ordinal : group) {
            if (ordinal >= material.size()) {
                return {};
            }
            const auto& region = regions_[material[ordinal]];
            if (region.shells_.empty()) {
                return {};
            }
            selected.push_back(region);
        }
        for (auto ordinal : group) {
            const auto& list = regions_[material[ordinal]].shells_;
            for (std::size_t i = 1; i < list.size(); ++i) {
                const auto v = encloses[list[i]];
                if (!v) {
                    continue;
                }
                if (!regions_[v].void_ || container[v]) {
                    return {};
                }
                container[v] = selected.size();
                changed.push_back(v);
                selected.push_back({{list[i]}, true});
            }
        }
        for (auto ordinal : group) {
            const auto outer = regions_[material[ordinal]].shells_.front();
            selected[container[around[outer]]].shells_.push_back(outer);
        }
        for (auto v : changed) {
            container[v] = 0;
        }
        changed.clear();
        auto part = Renumber(std::move(selected));
        if (!part) {
            return {};
        }
        result.push_back(std::move(*part));
    }
    return result;
}

/**
 * @brief Walks source entities in destination order without copying geometric data.
 * @param regions Ordered region list referring to this record's shells.
 * @return New canonical record using source canonical indices as its entity identifiers.
 */
std::optional<Topology> Topology::Renumber(std::vector<Region> regions) const {
    /*
     * All output entity sets are subsets of already numbered tables, so Meet cannot
     * exhaust the index type. Shell identity is the source index, even for shared faces.
     */
    Topology out;
    out.regions_ = std::move(regions);
    TopologyOrder              shells;
    std::vector<unsigned char> direction;
    for (std::size_t r = 0; r < out.regions_.size(); ++r) {
        auto& region = out.regions_[r];
        out.material_ += r != 0 && !region.void_;
        for (auto& s : region.shells_) {
            const auto original = s;
            s                   = *shells.Meet(original);
            if (s < out.shells_.size()) {
                continue;
            }
            auto& copy = out.shells_.emplace_back(shells_[original]);
            if (auto* surface = std::get_if<FaceShell<Index>>(&copy)) {
                ++out.face_shells_;
                for (auto& [f, forward] : surface->faces_) {
                    f = *out.faces_.Meet(f);
                    if (f == direction.size()) {
                        direction.push_back(forward);
                    }
                }
            }
        }
    }

    /*
     * Encounter edges in face sense but keep each loop in its original storage order.
     * Save the first position for each edge before filtering the source radial cycles.
     */
    std::vector<glm::uvec3> primary;
    out.loop_offsets_.reserve(direction.size() + 1);
    out.loop_offsets_.push_back(0);
    for (std::size_t f = 0; f < direction.size(); ++f) {
        const auto rings = *FaceLoops(out.faces_.Ids()[f]);
        for (std::size_t l = 0; l < rings.size(); ++l) {
            auto& loop = out.loops_.emplace_back(rings[l]);
            auto* list = std::get_if<0>(&loop);
            if (!list) {
                ++out.places_;
                continue;
            }
            out.places_ += list->size();
            for (std::size_t j = 0; j < list->size(); ++j) {
                const auto p = direction[f] ? j : list->size() - 1 - j;
                auto&      e = (*list)[p].first;
                e            = *out.edges_.Meet(e);
                if (e == primary.size()) {
                    primary.emplace_back(f, l, p);
                }
            }
        }
        out.loop_offsets_.push_back(out.loops_.size());
    }
    for (auto& shell : out.shells_) {
        if (std::holds_alternative<Index>(shell)) {
            continue;
        }
        auto* surface = std::get_if<FaceShell<Index>>(&shell);
        for (auto& e : surface ? surface->wires_ : std::get<1>(shell)) {
            e = *out.edges_.Meet(e);
        }
    }

    /*
     * The source was numbered from complete loops. Retaining whole faces therefore
     * retains exactly their uses. Rotate each surviving cycle to its new primary.
     */
    out.endpoints_.reserve(out.edges_.Ids().size());
    out.use_offsets_.reserve(out.edges_.Ids().size() + 1);
    out.use_offsets_.push_back(0);
    out.uses_.reserve(out.places_);
    for (auto source : out.edges_.Ids()) {
        const auto [a, b] = endpoints_[source];
        out.endpoints_.push_back({*out.vertices_.Meet(a), *out.vertices_.Meet(b)});
        const auto e     = out.endpoints_.size() - 1;
        const auto uses  = *EdgeUses(source);
        const auto first = out.uses_.size();
        auto       pivot = first;
        for (auto use : uses) {
            if (const auto f = out.faces_.Index(use.x)) {
                use.x = *f;
                if (e < primary.size() && use == primary[e]) {
                    pivot = out.uses_.size();
                }
                out.uses_.push_back(use);
            }
        }
        if (pivot != first) {
            std::rotate(out.uses_.begin() + first, out.uses_.begin() + pivot, out.uses_.end());
        }
        out.use_offsets_.push_back(out.uses_.size());
    }

    /*
     * Poles follow edge endpoints. Isolated vertices come last.
     */
    for (auto& loop : out.loops_) {
        if (auto* v = std::get_if<Index>(&loop)) {
            *v = *out.vertices_.Meet(*v);
        }
    }
    for (auto& shell : out.shells_) {
        if (auto* v = std::get_if<Index>(&shell)) {
            *v = *out.vertices_.Meet(*v);
        }
    }
    if (!out.CheckStructure()) {
        return {};
    }
    return out;
}

}
