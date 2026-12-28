/**
 * @file split.cc
 * @brief Closes planar partitions and publishes independent checked solids.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "split.h"
#include "division.h"
#include "imprint.h"
#include "plane-cut.h"
#include "roll-cut.h"
#include "round.h"
#include "ruled-cut.h"
#include "sheet.h"
#include "solid/blend/rounded-stock.h"
#include "solid/topo/components.h"
#include "solid/topo/incidence.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
/**
 * @brief Cancels paired internal edges and appends the closed section contours.
 * @param contours Reusable assembly workspace.
 * @param back Negative faces followed by the output caps.
 * @return False for branching or open boundaries. An empty section appends nothing.
 */
bool Detail::PlaneCut::AppendCaps(Contours& contours, std::vector<PlanarFace>& back) const {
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
                if (distances_[a] == 0. && distances_[b] == 0.) {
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
        return true;
    }
    auto support    = frame_;
    support.origin_ = points_[edges.front().x];
    return contours.Trace(std::span(edges).first(kept), support, {}, back);
}

namespace {
using Point = glm::dvec3;
using Faces = std::vector<PlanarFace>;

/**
 * @brief Validates the common caps and mirrors them onto the opposite partition.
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
    const auto first = back.size();
    if (!cut.AppendCaps(contours, back) || first == back.size()) {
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

}

/**
 * @brief Builds both sides of a plane cut before publishing any component.
 * @param body Original immutable boundary.
 * @param tool Infinite plane directed from back to front.
 * @param sheet Optional bounded sheet covering the cap, null for a full plane.
 * @param record Pending history or null for a geometry-only operation.
 * @return All closed components. A recorded miss returns an empty pair, other failures no value.
 */
[[nodiscard]] std::optional<BodyParts> Detail::Divide(
    const Body&            body,
    const PlaneForm&       tool,
    const Detail::Section* sheet,
    BodyDivision*          record) {
    Detail::PlaneCut cut;
    if (!cut.Prepare(body.Shell(), tool)) {
        if (record && cut.missed_) {
            KeepWhole(*record);
            return BodyParts{};
        }
        if (sheet) {
            return std::nullopt;
        }
        /*
         * A regenerated stock has no face ancestry map. Only the plain split
         * can use it, and both halves must preserve volume and first moments.
         */
        if (!record) {
            const auto frame = CutFrame(tool);
            if (!frame) {
                return std::nullopt;
            }
            if (const auto stock = ReadRoundedStock(body)) {
                const auto normal = glm::cross(frame->du_, frame->dv_);
                for (int i = 0; i < 3; ++i) {
                    const auto position = frame->origin_[i];
                    if (normal[i] == 0. || normal[(i + 1) % 3] != 0. || normal[(i + 2) % 3] != 0. ||
                        !(stock->low_[i] < position && position < stock->high_[i])) {
                        continue;
                    }
                    auto parts = SplitRoundedStock(*stock, i, position, normal[i] > 0.);
                    if (parts && Conserved(body, *parts)) {
                        return parts;
                    }
                    return std::nullopt;
                }
                auto parts = SplitObliqueRoll(*stock, *frame);
                if (parts && Conserved(body, *parts)) {
                    return parts;
                }
                return std::nullopt;
            }
            auto parts = SplitRuled(body.Shell(), *frame);
            if (parts && Conserved(body, *parts)) {
                return parts;
            }
        }
        bool missed = false;
        auto round  = Detail::SplitRound(body, tool, missed);
        if (record && missed) {
            KeepWhole(*record);
            return BodyParts{};
        }
        if (round && Conserved(body, *round) && (!record || TraceRound(*record, *round, tool))) {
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
    DivisionMap negative, positive;
    if (record) {
        negative.parents_.reserve(count);
        positive.parents_.reserve(count);
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!cut.Partition(body, i, contours, back, &front)) {
            return std::nullopt;
        }
        if (record) {
            negative.parents_.resize(back.size(), i);
            positive.parents_.resize(front.size(), i);
        }
    }
    BodyParts result;
    if (!Close(cut, contours, sheet, back, front)) {
        return std::nullopt;
    }
    const auto positivePoints = cut.SectionPoints(body);
    if (!Detail::BuildComponents(
            cut.points_, back, result.back_, record ? &negative.components_ : nullptr)) {
        return std::nullopt;
    }
    std::ranges::copy(positivePoints, cut.points_.begin() + body.Shell().vertices_.size());
    if (!Detail::BuildComponents(
            cut.points_, front, result.front_, record ? &positive.components_ : nullptr) ||
        !Conserved(body, result)) {
        return std::nullopt;
    }
    if (record && !TraceDivision(*record, result, cut, negative, positive)) {
        return {};
    }
    return result;
}

/**
 * @brief Divides an immutable solid by an unbounded plane.
 * @param body Input snapshot.
 * @param tool Oriented cutter.
 * @return Closed parts on each side or no cut.
 */
std::optional<BodyParts> SplitBody(const Body& body, const PlaneForm& tool) {
    return Detail::Divide(body, tool, nullptr, nullptr);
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
    return Detail::Divide(body, section.frame_, &section, nullptr);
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
    return SplitFaces(body, faces, std::span(&tool, 1));
}

/**
 * @brief Applies planes in order to every descendant of each selected face.
 * @param body Immutable straight-edged planar solid.
 * @param faces Distinct original face numbers in selection order.
 * @param tools Ordered plane cuts. Misses leave the current pieces unchanged.
 * @return Checked imprint with output ranges or no value on failure or no change.
 */
std::optional<FaceParts>
SplitFaces(const Body& body, std::span<const std::size_t> faces, std::span<const PlaneForm> tools) {
    return Detail::Imprint(body, faces, tools, nullptr);
}

/**
 * @brief Maintains face ranges and optional history across successive plane cuts.
 * @param body Input snapshot.
 * @param faces Distinct selected face numbers.
 * @param tools Plane tools in application order.
 * @param record Optional private history, discarded by the caller on failure.
 * @return Checked result or no value for a failed or empty imprint.
 */
std::optional<FaceParts> Detail::Imprint(
    const Body&                  body,
    std::span<const std::size_t> faces,
    std::span<const PlaneForm>   tools,
    SplitRecord*                 record) {
    const auto original = body.Counts().faces_;
    if (faces.empty() || faces.size() > original || faces.size() > 100000 || tools.empty() ||
        tools.size() > 4096) {
        return {};
    }
    std::vector<unsigned char> selected(original);
    for (auto face : faces) {
        if (face >= original || selected[face]) {
            return {};
        }
        selected[face] = 1;
    }

    FaceParts result;
    result.body_ = body;
    result.first_.assign(faces.begin(), faces.end());
    result.added_.resize(faces.size());
    std::vector<std::size_t> offsets;
    Faces                    pieces;
    for (const auto& tool : tools) {
        Detail::PlaneCut cut;
        if (!cut.Prepare(result.body_.Shell(), tool, selected)) {
            if (cut.missed_) {
                continue;
            }
            return {};
        }

        /*
         * Each old face emits one contiguous range. Prefix offsets preserve the
         * original selection order even when a concave face emits several islands.
         */
        const auto       count = selected.size();
        Detail::Contours contours(cut.points_);
        pieces.clear();
        pieces.reserve(count + faces.size());
        offsets.resize(count + 1);
        for (std::size_t i = 0; i < count; ++i) {
            if (!cut.Partition(
                    result.body_, i, contours, pieces, selected[i] ? &pieces : nullptr) ||
                pieces.size() <= offsets[i]) {
                return {};
            }
            offsets[i + 1] = pieces.size();
        }

        if (pieces.size() == count) {
            continue;
        }
        auto candidate = Body::FromFaces(cut.points_, pieces);
        if (!candidate || std::abs(candidate.Volume() - body.Volume()) > 1.e-9 * body.Volume() ||
            std::abs(candidate.Area() - body.Area()) > 1.e-9 * body.Area()) {
            return {};
        }

        if (record &&
            !TraceImprint(*record, result.body_.Shell(), candidate.Shell(), offsets, cut)) {
            return {};
        }

        selected.assign(pieces.size(), 0);
        for (std::size_t i = 0; i < faces.size(); ++i) {
            const auto begin = result.first_[i];
            const auto first = offsets[begin], last = offsets[begin + result.added_[i] + 1];
            result.first_[i] = first;
            result.added_[i] = last - first - 1;
            std::fill(selected.begin() + first, selected.begin() + last, 1);
        }
        result.body_ = std::move(candidate);
    }
    if (selected.size() == original) {
        return {};
    }
    return result;
}

}
