/**
 * @file division.cc
 * @brief Preserves the original numbering across face partition and component compaction.
 * @details Adapted from SolidCore split and history operations. See solid/NOTICE.
 */

#include "division.h"

#include "split.h"
#include "solid/topo/incidence.h"

#include <limits>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Labels descendants by original endpoints and the shared split vertex.
 * @param shell Original closed shell.
 * @param cut Plane classification and split vertices in the global point table.
 * @param fragments Empty destination keyed by unordered endpoint pairs.
 * @return True for an unambiguous source edge per fragment.
 */
bool TagEdges(const Boundary& shell, const PlaneCut& cut, ShellEdges& fragments) {
    if (cut.crossing_.size() != shell.edges_.size()) {
        return false;
    }
    fragments.reserve(shell.edges_.size() + cut.points_.size() - shell.vertices_.size());
    for (std::uint32_t i = 0; i < shell.edges_.size(); ++i) {
        const auto edge = shell.edges_[i];
        const auto a = shell.uses_[edge.x].vertex_, b = shell.uses_[edge.y].vertex_;
        const auto split = cut.crossing_[i];
        if (split == std::numeric_limits<std::uint32_t>::max()) {
            if (!fragments.emplace(EdgeKey(a, b), i).second) {
                return false;
            }
        } else if (
            !fragments.emplace(EdgeKey(a, split), i).second ||
            !fragments.emplace(EdgeKey(split, b), i).second) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Transfers the shared numbering into each local component without comparing coordinates.
 * @param record Accumulated output in side order.
 * @param bodies Independently closed shells.
 * @param side Side relative to the oriented tool.
 * @param map Face emission order and inverse compaction tables.
 * @param fragments All source edges and their fragments.
 * @param seen Number of surviving pieces per source edge.
 * @return False if a component is missing an ancestor or a cap.
 */
bool Append(
    BodyDivision&            record,
    std::span<const Body>    bodies,
    PieceSide                side,
    const DivisionMap&       map,
    const ShellEdges&        fragments,
    std::span<unsigned char> seen) {
    if (bodies.empty() || bodies.size() != map.components_.size()) {
        return false;
    }
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto& shell = bodies[i].Shell();
        const auto& ids   = map.components_[i];
        if (ids.faces_.size() != shell.faces_.size() ||
            ids.vertices_.size() != shell.vertices_.size()) {
            return false;
        }

        /*
         * Capping appends new faces after the last original face fragment.
         * Their edges can still be original edges lying in the tool plane.
         */
        auto& piece = record.pieces_.emplace_back();
        piece.body_ = bodies[i];
        piece.side_ = side;
        piece.faces_.resize(ids.faces_.size());
        bool capped = false;
        for (std::size_t j = 0; j < ids.faces_.size(); ++j) {
            const auto id = ids.faces_[j];
            if (id < map.parents_.size()) {
                piece.faces_[j] = map.parents_[id];
            } else {
                capped = true;
            }
        }
        if (!capped) {
            return false;
        }

        piece.edges_.resize(shell.edges_.size());
        for (std::size_t j = 0; j < shell.edges_.size(); ++j) {
            const auto  edge  = shell.edges_[j];
            const auto& a     = shell.uses_[edge.x];
            const auto& b     = shell.uses_[edge.y];
            const auto  key   = EdgeKey(ids.vertices_[a.vertex_], ids.vertices_[b.vertex_]);
            const auto  found = fragments.find(key);
            if (found != fragments.end()) {
                piece.edges_[j] = found->second;
                if (++seen[found->second] > 2) {
                    return false;
                }
            } else {
                const auto left  = piece.faces_[shell.loops_[a.loop_].face_];
                const auto right = piece.faces_[shell.loops_[b.loop_].face_];
                if (left.has_value() == right.has_value()) {
                    return false;
                }
            }
        }
    }
    return true;
}

}

/**
 * @brief Assigns identity ancestry without rebuilding or duplicating the source shell.
 * @param record Private division with retained operand.
 */
void KeepWhole(BodyDivision& record) {
    const auto count = record.source_.Counts();
    auto&      piece = record.pieces_.emplace_back();
    piece.body_      = record.source_;
    piece.faces_.reserve(count.faces_);
    piece.edges_.reserve(count.edges_);
    for (std::size_t i = 0; i < count.faces_; ++i) {
        piece.faces_.emplace_back(i);
    }
    for (std::size_t i = 0; i < count.edges_; ++i) {
        piece.edges_.emplace_back(i);
    }
}

/**
 * @brief Checks that all original edges occur once or on both sides of the section.
 * @param record Pending result.
 * @param parts Both groups of validated solids.
 * @param cut Shared intersection table.
 * @param back Back compaction maps and source face ids.
 * @param front Front compaction maps and source face ids.
 * @return True only when every inherited fragment has an origin.
 */
bool TraceDivision(
    BodyDivision&      record,
    const BodyParts&   parts,
    const PlaneCut&    cut,
    const DivisionMap& back,
    const DivisionMap& front) {
    const auto&                shell = record.source_.Shell();
    ShellEdges                 fragments;
    std::vector<unsigned char> seen(shell.edges_.size());
    record.pieces_.reserve(parts.back_.size() + parts.front_.size());
    if (!TagEdges(shell, cut, fragments) ||
        !Append(record, parts.back_, PieceSide::BACK, back, fragments, seen) ||
        !Append(record, parts.front_, PieceSide::FRONT, front, fragments, seen)) {
        return false;
    }

    /*
     * Crossing edges contribute one segment to each side. An intact edge
     * may be shared by the two caps only when both endpoints lie on the cut.
     */
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const auto edge    = shell.edges_[i];
        const bool onPlane = cut.distances_[shell.uses_[edge.x].vertex_] == 0. &&
                             cut.distances_[shell.uses_[edge.y].vertex_] == 0.;
        const bool crossed = cut.crossing_[i] != std::numeric_limits<std::uint32_t>::max();
        if (!seen[i] || (crossed && seen[i] != 2) || (!crossed && !onPlane && seen[i] != 1)) {
            return false;
        }
    }
    return true;
}

}

namespace XOS::TS::Solid {

/**
 * @brief Validates the finite sheet before publishing a geometric result or a confirmed miss.
 * @param body Target planar shell.
 * @param sheet Oriented bounded region with optional holes.
 * @return Recorded components or no value on unsafe or insufficient coverage.
 */
std::optional<BodyDivision> DivideBodyBySheet(const Body& body, const Region& sheet) {
    Detail::Section section;
    if (!body || Detail::PrepareLoops(sheet.outer_, sheet.holes_, sheet.frame_, section) !=
                     BodyStatus::SUCCESS) {
        return {};
    }
    BodyDivision record;
    record.source_ = body;
    if (!Detail::Divide(body, section.frame_, &section, &record)) {
        return {};
    }
    return record;
}

}
