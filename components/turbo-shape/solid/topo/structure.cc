/**
 * @file structure.cc
 * @brief Checks the combinatorial invariants of a numbered boundary record.
 * @details C++20 adaptation of SolidCore cad-values brep/topology.rs. See solid/NOTICE.
 */

#include "topology.h"

namespace XOS::TS::Solid {

/**
 * @brief Validates topology alone, including nonmanifold junction records and isolated wires.
 * @return False for broken loops, invalid shell membership or inconsistent face sides.
 */
bool Topology::CheckStructure() const {
    if (regions_.empty() || regions_.front().void_ || shells_.empty()) {
        return false;
    }

    /*
     * A closed shell has one surrounding region and one enclosed region. Every other
     * shell has only the surrounding side. Repeated ownership in one region is invalid.
     */
    std::vector<std::size_t>   last(shells_.size());
    std::vector<unsigned char> listed(shells_.size()), outer(shells_.size());
    for (std::size_t r = 0; r < regions_.size(); ++r) {
        const auto& list = regions_[r].shells_;
        if (r &&
            (list.empty() || !std::holds_alternative<FaceShell<Index>>(shells_[list.front()]))) {
            return false;
        }
        for (auto s : list) {
            if (last[s] == r + 1 || ++listed[s] > 2) {
                return false;
            }
            last[s] = r + 1;
        }
        if (r) {
            ++outer[list.front()];
        }
    }

    /*
     * Check the entire directed chain, including the join between last and first.
     * A pole is legal only after the outer edge loop.
     */
    for (std::size_t f = 0; f < faces_.Ids().size(); ++f) {
        const auto rings = *FaceLoops(f);
        if (rings.empty() || rings.front().index() != 0) {
            return false;
        }
        for (const auto& ring : rings) {
            const auto* edges = std::get_if<0>(&ring);
            if (!edges) {
                continue;
            }
            if (edges->empty()) {
                return false;
            }
            const auto& tail = edges->back();
            auto        end  = endpoints_[tail.first][tail.second];
            for (const auto& [e, forward] : *edges) {
                if (end != endpoints_[e][!forward]) {
                    return false;
                }
                end = endpoints_[e][forward];
            }
        }
    }

    /*
     * Track side incidence independently of region ownership. Count uses within each
     * shell, so another shell sharing an edge cannot close an open boundary.
     */
    std::vector<std::size_t>   first(faces_.Ids().size());
    std::vector<unsigned char> sides(first.size()), counts(endpoints_.size());
    std::vector<Index>         touched;
    for (std::size_t s = 0; s < shells_.size(); ++s) {
        const auto& shell   = shells_[s];
        const auto* surface = std::get_if<FaceShell<Index>>(&shell);
        if (!std::holds_alternative<Index>(shell)) {
            const auto& wires = surface ? surface->wires_ : std::get<1>(shell);
            if (surface ? surface->faces_.empty() : wires.empty()) {
                return false;
            }
            for (auto wire : wires) {
                if (use_offsets_[wire] != use_offsets_[std::size_t(wire) + 1]) {
                    return false;
                }
            }
        }
        if (!surface) {
            if (listed[s] != 1 || outer[s]) {
                return false;
            }
            continue;
        }
        for (const auto& [f, forward] : surface->faces_) {
            const auto bit = 1u << forward;
            if (first[f] == s + 1 || (sides[f] & bit)) {
                return false;
            }
            first[f] = s + 1;
            sides[f] |= bit;
            const auto rings = *FaceLoops(f);
            for (const auto& ring : rings) {
                if (const auto* edges = std::get_if<0>(&ring)) {
                    for (const auto& use : *edges) {
                        auto& count = counts[use.first];
                        if (!count) {
                            touched.push_back(use.first);
                        }
                        count = count ? 2 : 1;
                    }
                }
            }
        }
        bool closed = true;
        for (auto e : touched) {
            closed &= counts[e] >= 2;
            counts[e] = 0;
        }
        touched.clear();
        if (listed[s] != 1 + int(closed) || outer[s] != int(closed)) {
            return false;
        }
    }
    for (auto side : sides) {
        if (!side) {
            return false;
        }
    }
    return true;
}

}
