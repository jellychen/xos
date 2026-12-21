/**
 * @file body-compound.cc
 * @brief Joins disjoint body snapshots and partitions them with retained provenance.
 * @details Adapts SolidCraft HeldKernel::join_pieces and HeldBody::parts. See solid/NOTICE.
 */

#include "body-compound.h"

#include <numeric>

namespace XOS::TS::Solid {

/**
 * @brief Retains pre-separated bodies in the caller's order.
 * @param bodies Independent validated shells with no mutual contact.
 * @return Group with identity source mapping, or no value for invalid input.
 */
std::optional<BodyCompound> BodyCompound::JoinPieces(std::span<const Body> bodies) {
    if (bodies.size() < 2 || bodies.size() - 1 > UINT32_MAX) {
        return {};
    }
    for (const auto& body : bodies) {
        if (!body) {
            return {};
        }
    }
    BodyCompound out;
    out.pieces_.assign(bodies.begin(), bodies.end());
    out.sources_.resize(bodies.size());
    std::iota(out.sources_.begin(), out.sources_.end(), std::uint32_t{});
    return out;
}

/**
 * @brief Retains the selected pieces, preserving original face and edge provenance.
 * @param groups Material ordinals local to this group.
 * @return Independent snapshot groups or no result if any selection fails.
 */
std::optional<std::vector<BodyCompound>> BodyCompound::Parts(
    std::span<const std::vector<std::size_t>> groups) const {
    std::vector<BodyCompound> result;
    std::vector<std::size_t>  seen(pieces_.size());
    result.reserve(groups.size());
    for (const auto& group : groups) {
        if (group.empty()) {
            return {};
        }
        BodyCompound part;
        part.pieces_.reserve(group.size());
        part.sources_.reserve(group.size());
        for (auto i : group) {
            if (i >= pieces_.size() || seen[i] == result.size() + 1) {
                return {};
            }
            seen[i] = result.size() + 1;
            part.pieces_.push_back(pieces_[i]);
            part.sources_.push_back(sources_[i]);
        }
        result.push_back(std::move(part));
    }
    return result;
}

/**
 * @brief Combines native shells in one exterior with a bounded region per piece.
 * @return Canonical incidence and stable input handles or no value on overflow.
 */
std::optional<Topology> BodyCompound::Numbered() const {
    HeldTopology input;
    std::size_t  faces = 0, edges = 0;
    for (const auto& piece : pieces_) {
        faces += piece.Shell().faces_.size();
        edges += piece.Shell().edges_.size();
    }
    if (faces > UINT32_MAX || edges > UINT32_MAX) {
        return {};
    }
    input.faces_.reserve(faces);
    input.edges_.reserve(edges);
    input.regions_.resize(pieces_.size() + 1);
    input.regions_.front().shells_.reserve(pieces_.size());
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        input.Append(pieces_[i], sources_[i], i + 1);
    }
    return Topology::Canonical(input);
}

}
