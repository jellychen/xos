/**
 * @file split.cc
 * @brief Closes planar partitions and publishes independent checked solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "split.h"
#include "plane-cut.h"
#include "round.h"
#include "sheet.h"
#include "solid/topo/components.h"
#include "solid/topo/incidence.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Faces = std::vector<PlanarFace>;

/**
 * @brief Cancels internal plane edges and traces the common cap exactly once.
 * @param cut Global plane classification.
 * @param contours Reusable ring assembly.
 * @param sheet Optional bounded sheet, null for the infinite plane.
 * @param back Negative side, receiving outward caps.
 * @param front Positive side, receiving the opposite caps.
 * @return False if the exposed boundary is empty, branching or open.
 */
[[nodiscard]] bool Close(
    const Detail::PlaneCut& cut,
    Detail::Contours&       contours,
    const Detail::Section*  sheet,
    Faces&                  back,
    Faces&                  front) {
    /*
     * Reverse the back-side boundary to obtain the outward cap orientation.
     * Existing coplanar faces can already cover part of the cutting plane.
     */
    std::vector<glm::uvec2> edges;
    for (const auto& face : back) {
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            const auto& ring = i ? face.holes_[i - 1] : face.outer_;
            auto        a    = ring.back();
            for (auto b : ring) {
                if (cut.distances_[a] == 0. && cut.distances_[b] == 0.) {
                    edges.emplace_back(b, a);
                }
                a = b;
            }
        }
    }

    /*
     * Equal undirected keys must cancel in opposite pairs.
     */
    const auto key = [](glm::uvec2 e) { return Detail::EdgeKey(e.x, e.y); };
    std::ranges::sort(edges, {}, key);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < edges.size();) {
        const auto e = edges[i++];
        if (i < edges.size() && key(edges[i]) == key(e)) {
            if (edges[i++] != glm::uvec2(e.y, e.x) ||
                (i < edges.size() && key(edges[i]) == key(e))) {
                return false;
            }
        } else {
            edges[kept++] = e;
        }
    }
    /*
     * Rebase the cap near the workpiece even if the infinite tool has
     * a parameter origin far away along one of its tangent directions.
     */
    if (!kept) {
        return false;
    }
    auto support     = cut.frame_;
    support.origin_  = cut.points_[edges.front().x];
    const auto first = back.size();
    if (!contours.Trace(std::span(edges).first(kept), support, {}, back)) {
        return false;
    }
    for (auto i = first; i < back.size(); ++i) {
        if (sheet) {
            const auto      patch = Detail::ProjectFace(cut.points_, back[i], sheet->frame_);
            Detail::Section cap;
            if (Detail::PrepareLoops(patch.outer_, patch.holes_, patch.frame_, cap) !=
                    BodyStatus::SUCCESS ||
                !Detail::CoversSection(*sheet, cap)) {
                return false;
            }
        }
        auto& face     = front.emplace_back(back[i]);
        face.reversed_ = true;
        std::ranges::reverse(face.outer_);
        for (auto& hole : face.holes_) {
            std::ranges::reverse(hole);
        }
    }
    return true;
}

/**
 * @brief Verifies conservation independently of the component topology checks.
 * @param body Source solid.
 * @param parts Candidate partition.
 * @return True for matching volume and first moments around the source centroid.
 */
[[nodiscard]] bool Conserved(const Body& body, const BodyParts& parts) noexcept {
    double volume = 0.;
    Point  moment{};
    for (const auto* side : {&parts.back_, &parts.front_}) {
        for (const auto& piece : *side) {
            volume += piece.Volume();
            moment += piece.Volume() * (piece.Centroid() - body.Centroid());
        }
    }
    const double error = body.Volume() * 1.e-9;
    return std::abs(volume - body.Volume()) <= error &&
           glm::length(moment) <= error * std::sqrt(body.Area());
}

/**
 * @brief Builds both sides of a plane cut before publishing any component.
 * @param body Original immutable boundary.
 * @param tool Infinite plane directed from back to front.
 * @param sheet Optional bounded sheet covering the cap, null for a full plane.
 * @return All components or no result for a miss or unresolved partition.
 */
[[nodiscard]] std::optional<BodyParts>
Divide(const Body& body, const PlaneForm& tool, const Detail::Section* sheet) {
    Detail::PlaneCut cut;
    if (!cut.Prepare(body.Shell(), tool)) {
        if (sheet) {
            return std::nullopt;
        }
        auto round = Detail::SplitRound(body, tool);
        if (round && Conserved(body, *round)) {
            return round;
        }
        return std::nullopt;
    }

    /*
     * Do not expose a side until both new caps and all shell checks succeed.
     */
    Detail::Contours contours(cut.points_);
    Faces            back, front;
    const auto       count = body.Counts().faces_;
    back.reserve(count + 1);
    front.reserve(count + 1);
    for (std::size_t i = 0; i < count; ++i) {
        if (!cut.Partition(body, i, contours, back, &front)) {
            return std::nullopt;
        }
    }
    BodyParts result;
    if (!Close(cut, contours, sheet, back, front) ||
        !Detail::BuildComponents(cut.points_, back, result.back_) ||
        !Detail::BuildComponents(cut.points_, front, result.front_) || !Conserved(body, result)) {
        return std::nullopt;
    }
    return result;
}

}

/**
 * @brief Divides an immutable solid by an unbounded plane.
 * @param body Input snapshot.
 * @param tool Oriented cutter.
 * @return Closed parts on each side or no cut.
 */
std::optional<BodyParts> SplitBody(const Body& body, const PlaneForm& tool) {
    return Divide(body, tool, nullptr);
}

/**
 * @brief Divides a planar solid only where a finite sheet fully spans the cut.
 * @param body Input snapshot.
 * @param sheet Planar region with optional holes.
 * @return All closed parts or no result for an incomplete or ambiguous cut.
 */
std::optional<BodyParts> SplitBodyBySheet(const Body& body, const Region& sheet) {
    Detail::Section section;
    if (Detail::PrepareLoops(sheet.outer_, sheet.holes_, sheet.frame_, section) !=
        BodyStatus::SUCCESS) {
        return std::nullopt;
    }
    return Divide(body, section.frame_, &section);
}

/**
 * @brief Rebuilds selected faces and their incident edges in one candidate shell.
 * @param body Immutable source.
 * @param faces Unique indices in user order.
 * @param tool Plane used for every selected face.
 * @return Complete imprint or no result when invalid, unchanged or unsafe.
 */
std::optional<FaceParts>
SplitFaces(const Body& body, std::span<const std::size_t> faces, const PlaneForm& tool) {
    const auto count = body.Counts().faces_;
    if (faces.empty() || faces.size() > count || faces.size() > 100000) {
        return std::nullopt;
    }
    std::vector<unsigned char> selected(count);
    for (auto id : faces) {
        if (id >= count || selected[id]) {
            return std::nullopt;
        }
        selected[id] = 1;
    }
    Detail::PlaneCut cut;
    if (!cut.Prepare(body.Shell(), tool, selected)) {
        return std::nullopt;
    }

    /*
     * Keep original traversal order and report the additions in selection order.
     */
    Detail::Contours contours(cut.points_);
    Faces            pieces;
    pieces.reserve(count + faces.size());
    std::vector<std::size_t> added(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto before = pieces.size();
        if (!cut.Partition(body, i, contours, pieces, selected[i] ? &pieces : nullptr)) {
            return std::nullopt;
        }
        added[i] = pieces.size() - before - 1;
    }
    if (pieces.size() == count) {
        return std::nullopt;
    }
    FaceParts result;
    result.body_ = Body::FromFaces(cut.points_, pieces);
    if (!result.body_ || std::abs(result.body_.Volume() - body.Volume()) > 1.e-9 * body.Volume() ||
        std::abs(result.body_.Area() - body.Area()) > 1.e-9 * body.Area()) {
        return std::nullopt;
    }
    result.added_.reserve(faces.size());
    for (auto id : faces) {
        result.added_.push_back(added[id]);
    }
    return result;
}

}
