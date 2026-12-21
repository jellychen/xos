/**
 * @file separate-bodies.cc
 * @brief Separates exterior shells with their entire nested topology.
 * @details Adapts SmBrep::CreateOneBrepPerBody and sm_CollectNestedTopology. See solid/NOTICE.
 */

#include "topology.h"

namespace XOS::TS::Solid {

/**
 * @brief Traverses shell mates and region siblings from each exterior shell.
 * @return Independent records with source identifiers or no value on inconsistent ownership.
 */
std::optional<std::vector<Topology>> Topology::SeparateBodies() const {
    std::vector<Topology> result;
    if (shells_.empty() && regions_.size() == 1 && !regions_.front().void_) {
        return result;
    }
    if (!CheckStructure()) {
        return {};
    }
    const auto& exterior = regions_.front().shells_;
    if (exterior.size() == 1) {
        auto only = Renumber(regions_);
        if (!only) {
            return {};
        }
        result.push_back(std::move(*only));
        return result;
    }

    /*
     * Two oriented shell sides in SMLib refer to one shared shell here. The first
     * shell of each bounded region is the mate reached from its surrounding region.
     * Open shells have no second side.
     */
    std::vector<std::size_t> inside(shells_.size());
    for (std::size_t r = 1; r < regions_.size(); ++r) {
        inside[regions_[r].shells_.front()] = r;
    }
    std::vector<unsigned char> marked(shells_.size());
    std::vector<Index>         pending;
    std::size_t                visited = 0;
    result.reserve(exterior.size());
    for (auto root : exterior) {
        std::vector<Region> selected{
            {{root}, false}
        };
        pending.push_back(root);
        while (!pending.empty()) {
            const auto shell = pending.back();
            pending.pop_back();
            if (marked[shell]) {
                return {};
            }
            marked[shell] = 1;
            ++visited;
            if (const auto r = inside[shell]) {
                const auto& region = regions_[r];
                selected.push_back(region);
                pending.insert(pending.end(), region.shells_.begin() + 1, region.shells_.end());
            }
        }
        auto body = Renumber(std::move(selected));
        if (!body) {
            return {};
        }
        result.push_back(std::move(*body));
    }
    if (visited != shells_.size()) {
        return {};
    }
    return result;
}

}
