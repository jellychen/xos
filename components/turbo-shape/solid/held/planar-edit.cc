/**
 * @file planar-edit.cc
 * @brief Preserves oriented supports, holes and local ancestry for held planar sheets.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-edit.h"
#include "held-kernel.h"
#include "solid/affine/orthogonal.h"
#include "solid/construct/extrude.h"
#include "solid/construct/sheet-boundary.h"
#include "solid/offset/offset.h"
#include "solid/query/plane-recognition.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Translates homogeneous control points without changing knots or weights.
 * @param curve Retained trim.
 * @param delta Model-space shift.
 * @return Shifted curve or no value for invalid coordinates.
 */
std::optional<Curve> Shift(const Curve& curve, Point delta) {
    if (delta == Point(0.)) {
        return curve;
    }
    const auto              poles = curve.Controls();
    std::vector<glm::dvec4> moved;
    moved.reserve(poles.size());
    for (const auto p : poles) {
        moved.emplace_back(Point(p) + delta * p.w, p.w);
    }
    return Curve::Adopt(Basis(curve.Space()), std::move(moved));
}

/**
 * @brief Checks offset arguments before consulting any topology.
 * @param distance Signed normal displacement.
 * @param tolerance Permitted seam distance.
 * @return True inside the reference parameter bounds.
 */
bool Valid(double distance, double tolerance) noexcept {
    return std::abs(distance) < 1.e6 && tolerance >= 1.e-6 && tolerance <= 10.;
}

/**
 * @brief Gives the outward normal for the current chart.
 * @param frame Oriented support.
 * @return Unit normal.
 */
Point Normal(const PlaneForm& frame) noexcept {
    auto n = glm::cross(frame.du_, frame.dv_);
    return Detail::Unitize(n) ? n : Point(0.);
}
}

/**
 * @brief Adds an existing trim with an optional parallel translation.
 * @param sheet Boundary record.
 * @param face Source face.
 * @param loop Zero for the outer rim or the local hole number.
 * @param delta Translation of every homogeneous pole.
 * @return False on invalid incidence or an unrepresentable displacement.
 */
bool Detail::PlanarEdit::Copy(const PlanarSheet& sheet, Index face, Index loop, Point delta) {
    const auto& top   = sheet.Incidence();
    const auto  rings = top.FaceLoops(face);
    if (!rings || loop >= rings->size()) {
        return false;
    }
    if (retained_.empty()) {
        original_ = sheet.Edges();
        shift_    = delta;
        retained_.resize(original_.size(), glm::uvec3(PlanarHistory::generated_));
    } else if (original_.data() != sheet.Edges().data() || shift_ != delta) {
        return false;
    }
    for (const auto& use : std::get<0>((*rings)[loop])) {
        auto& entry = retained_[top.Edges().Ids()[use.first]];
        if (entry.x != PlanarHistory::generated_) {
            return false;
        }
        entry = {face, use.first, loop};
        ++copies_;
    }
    return true;
}

/**
 * @brief Appends a straight spatial edge.
 * @param a Initial vertex.
 * @param b Final vertex.
 * @param origin Source face, edge and loop.
 * @return True for a finite nonempty edge.
 */
bool Detail::PlanarEdit::Line(Point a, Point b, glm::uvec3 origin) {
    auto edge = Curve::LineChecked(a, b);
    if (!edge) {
        return false;
    }
    edges_.push_back(std::move(*edge));
    origins_.push_back(origin);
    return true;
}

/**
 * @brief Rebuilds the sheet and protects island ownership before publishing history.
 * @param count Expected number of material faces.
 * @param history Optional result-to-source map.
 * @return Validated sheet or no value on a collapsed edge or change in nesting.
 */
std::optional<PlanarSheet> Detail::PlanarEdit::Finish(
    std::size_t    count,
    PlanarHistory* history) && {
    /*
     * Preserve creation order even when canonical loops have been rotated or reversed.
     */
    edges_.reserve(edges_.size() + copies_);
    origins_.reserve(origins_.size() + copies_);
    for (std::size_t i = 0; i < retained_.size(); ++i) {
        if (retained_[i].x == PlanarHistory::generated_) {
            continue;
        }
        auto curve = Shift(original_[i], shift_);
        if (!curve) {
            return {};
        }
        edges_.push_back(std::move(*curve));
        origins_.push_back(retained_[i]);
    }
    auto result = PlanarSheet::Build(std::move(edges_), &chart_);
    if (!result || result->Incidence().Faces().Ids().size() != count) {
        return {};
    }
    result->natural_domain_ = natural_domain_;
    if (corners_) {
        result->corners_ = *corners_;
    }
    const auto&   top = result->Incidence();
    const auto    ids = top.Edges().Ids();
    PlanarHistory step;
    if (history) {
        step.faces_.reserve(count);
        step.edges_.reserve(ids.size());
        for (const auto id : ids) {
            step.edges_.push_back(origins_[id].y);
        }
    }
    for (std::size_t f = 0; f < count; ++f) {
        const auto loops  = *top.FaceLoops(f);
        const auto source = origins_[ids[std::get<0>(loops.front()).front().first]].x;
        for (std::size_t j = 0; j < loops.size(); ++j) {
            const auto& rim      = std::get<0>(loops[j]);
            const auto  original = origins_[ids[rim.front().first]].z;
            if ((original == 0) != (j == 0)) {
                return {};
            }
            for (const auto& use : rim) {
                const auto entry = origins_[ids[use.first]];
                if (entry.x != source || entry.z != original) {
                    return {};
                }
            }
        }
        if (history) {
            step.faces_.push_back(source);
        }
    }
    if (history) {
        *history = std::move(step);
    }
    return result;
}

/**
 * @brief Constructs independent planar faces from unordered closed spatial curves.
 * @param loops Straight or rational edges of disjoint rings, holes and islands.
 * @return Immutable planar sheet, or no value for ambiguous nesting or invalid geometry.
 */
std::optional<PlanarSheet> HeldKernel::PlanarFaces(std::span<const PlacedSegment> loops) {
    return Solid::PlanarFaces(loops);
}

/**
 * @brief Copies selected planar faces onto their parallel support.
 * @param sheet Immutable planar sheet.
 * @param faces Local faces to copy, with duplicate selections ignored.
 * @param distance Signed distance along the support normal. Zero copies the faces.
 * @param tolerance Allowed stitching distance in model units.
 * @param history Optional source ids, unchanged on failure.
 * @return A checked sheet or no value if the selected trims cannot be preserved.
 */
std::optional<PlanarSheet> HeldKernel::OffsetSurface(
    const PlanarSheet&           sheet,
    std::span<const std::size_t> faces,
    double                       distance,
    double                       tolerance,
    PlanarHistory*               history) {
    if (faces.empty() || !Valid(distance, tolerance)) {
        return {};
    }
    const auto&                top = sheet.Incidence();
    std::vector<unsigned char> seen(top.Faces().Ids().size());
    std::size_t                count = 0;
    Detail::PlanarEdit         edit(sheet);
    const auto                 delta = distance * Normal(edit.chart_.frame_);
    if (distance != 0.) {
        /*
         * SmPlane::Transform translates the control net first, then recovers its frame.
         */
        auto net = sheet.Support();
        for (std::size_t i = 0; i < net.controls_.size(); ++i) {
            (*edit.corners_)[i] += delta;
            net.controls_[i] = glm::dvec4((*edit.corners_)[i], 1.);
        }
        const auto                     surface = Surface::Nurbs(std::move(net));
        std::optional<ParametricPlane> plane;
        for (double scale : {1., 10., 100., 1000.}) {
            plane = RecognizePlane(surface, scale);
            if (plane) {
                break;
            }
        }
        if (!plane) {
            return {};
        }
        edit.chart_.frame_ = plane->frame_;
        edit.chart_.scale_ = plane->scale_;
    }
    for (const auto f : faces) {
        if (f >= seen.size()) {
            return {};
        }
        if (seen[f]) {
            continue;
        }
        seen[f] = 1;
        ++count;
        const auto loops = *top.FaceLoops(f);
        for (Index j = 0; j < loops.size(); ++j) {
            if (!edit.Copy(sheet, Index(f), j, delta)) {
                return {};
            }
        }
    }
    return std::move(edit).Finish(count, history);
}

/**
 * @brief Copies coplanar bounded faces from a retained solid or selection.
 * @param body Source solid or selected faces.
 * @param faces Local indices of faces sharing an oriented plane.
 * @param distance Signed distance along their common outward normal.
 * @param tolerance Allowed stitching distance in model units.
 * @param history Optional input face and edge numbers on success.
 * @return A checked planar sheet, or no value if disjoint trims cannot be certified.
 */
std::optional<PlanarSheet> HeldKernel::OffsetSurface(
    SheetView                    body,
    std::span<const std::size_t> faces,
    double                       distance,
    double                       tolerance,
    PlanarHistory*               history) {
    const auto& native = body.Source().Native();
    const auto& shell  = native.Shell();
    if (faces.empty() || !Valid(distance, tolerance) || shell.geometry_) {
        return {};
    }
    Detail::PlanarEdit         edit;
    std::vector<unsigned char> seen(body.Size());
    std::size_t                count = 0;
    Point                      delta{};
    for (const auto f : faces) {
        const auto source = body.Face(f);
        if (!source) {
            return {};
        }
        if (seen[f]) {
            continue;
        }
        seen[f]    = 1;
        auto frame = shell.faces_[source->first].plane_;
        if (source->second) {
            frame.du_ = -frame.du_;
        }
        const auto n = Normal(frame);
        if (++count == 1) {
            delta              = n * distance;
            edit.chart_.frame_ = frame;
            edit.chart_.frame_.origin_ += delta;
        } else if (glm::dot(n, Normal(edit.chart_.frame_)) < 1. - 1.e-12) {
            return {};
        }
        Index j = 0;
        for (const auto& loop : native.FaceLoops(source->first)) {
            for (Index k = 0; k < loop.size_; ++k) {
                const auto& use  = shell.uses_[loop.first_ + k];
                const auto  edge = body.EdgeIndex(use.edge_);
                const auto  a    = shell.vertices_[use.vertex_] + delta;
                const auto  b    = shell.vertices_[shell.uses_[use.next_].vertex_] + delta;
                if (!edge || !edit.Line(a, b, {Index(f), *edge, j})) {
                    return {};
                }
            }
            ++j;
        }
    }
    return std::move(edit).Finish(count, history);
}

/**
 * @brief Thickens one bounded planar face into a checked solid.
 * @param sheet Single material face with optional holes.
 * @param thickness Signed distance along its normal.
 * @param symmetric Split the magnitude equally about the support.
 * @return Checked solid or no value for an unsupported profile.
 */
std::optional<HeldBody>
HeldKernel::Thicken(const PlanarSheet& sheet, double thickness, bool symmetric) {
    const auto& top   = sheet.Incidence();
    const auto  loops = top.FaceLoops(0);
    if (!loops || top.Faces().Ids().size() != 1 ||
        !(std::abs(thickness) >= 2. * ZoneTolerance() && std::abs(thickness) <= 1.e6)) {
        return {};
    }
    const auto  ids   = top.Edges().Ids();
    const auto  edges = sheet.Edges();
    const auto& chart = sheet.Chart();
    if (std::ranges::all_of(edges, [](const Curve& c) { return c.Controls().size() == 2; })) {
        Region section;
        section.frame_ = chart.frame_;
        for (const auto& ring : *loops) {
            auto& points = section.outer_.empty() ? section.outer_ : section.holes_.emplace_back();
            const auto& uses = std::get<0>(ring);
            points.reserve(uses.size());
            for (const auto& [id, forward] : uses) {
                const auto poles = edges[ids[id]].Controls();
                const auto p     = forward ? poles.front() : poles.back();
                points.push_back(Detail::SheetPoint(chart, Point(p) / p.w));
            }
        }
        return Hold(Solid::Thicken(section, thickness, symmetric));
    }
    if (loops->size() != 1) {
        return {};
    }
    const auto         n     = Normal(chart.frame_);
    const auto         delta = n * (symmetric ? -.5 * thickness : 0.);
    std::vector<Curve> profile;
    profile.reserve(edges.size());
    for (const auto& [id, forward] : std::get<0>(loops->front())) {
        auto curve = Shift(edges[ids[id]], delta);
        if (curve && !forward) {
            curve = curve->ReversedChecked();
        }
        if (!curve) {
            return {};
        }
        profile.push_back(std::move(*curve));
    }
    return Hold(Solid::Extrude(profile, n * thickness));
}

}
