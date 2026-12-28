/**
 * @file rim-face.cc
 * @brief Preserves native cylinder, cap and ruled-sheet trim intervals after end edits.
 * @details Adapted from NVIDIA USD BRep SmSurface, SmFace and SmPrimitiveCreation. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rim-face.h"

#include "rim-trace.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Appends a directed line with its physical parameter range intact.
 * @param face Destination loop.
 * @param a Start in native UV.
 * @param b End in native UV.
 * @param lo Lower curve parameter.
 * @param hi Upper curve parameter.
 * @return False for a collapsed interval.
 */
bool Line(RimFace& face, glm::dvec2 a, glm::dvec2 b, double lo, double hi) {
    const auto basis = Basis::Create(1, std::array{lo, lo, hi, hi});
    if (!basis || a == b) {
        return false;
    }
    const std::array poles{glm::dvec4(a, 0., 1.), glm::dvec4(b, 0., 1.)};
    auto             curve = Curve::Create(*basis, poles);
    if (!curve) {
        return false;
    }
    face.loop_.push_back(std::move(*curve));
    return true;
}

/**
 * @brief Retains the rational circle of an unedited cap in its oriented plane.
 * @param face Destination cap.
 * @param wall Full stock wall.
 * @param radius Stock radius.
 * @param upper Selects the upper cap.
 * @return True for a complete four-quarter loop.
 */
bool Circle(RimFace& face, const Surface& wall, double radius, bool upper) {
    const auto&      space = wall.ControlNet()->basis_[0];
    const auto&      plane = std::get<PlaneForm>(*face.surface_.Form());
    const auto       r     = radius / glm::length(plane.du_);
    const std::array rays{
        glm::dvec2(r, 0.), glm::dvec2(0., r), glm::dvec2(-r, 0.), glm::dvec2(0., -r)};
    std::array<glm::dvec4, 9> poles;
    for (std::size_t i = 0; i < 9; ++i) {
        const auto k = i / 2 + (upper ? 3 : 2);
        auto       p = rays[k % 4];
        if (i % 2) {
            p += rays[(k + 1) % 4];
        }
        poles[i] = glm::dvec4(.5 + p, 0., 1.) * wall.ControlNet()->controls_[i].w;
    }
    auto curve = Curve::Create(space, poles);
    if (!curve) {
        return false;
    }
    face.loop_.push_back(std::move(*curve));
    return true;
}

}

/**
 * @brief Bounds the ruled face by four lines, without inserting internal surface knots.
 * @param sheet Full ruled sheet.
 * @return Complete positive rectangular boundary in native units.
 */
std::optional<RimFace> RimFace::Bevel(Surface sheet) {
    const auto* net = sheet.ControlNet();
    if (!net || net->basis_[0].Degree() != 3 || net->basis_[0].Range().x != 0. ||
        net->basis_[1].Degree() != 1 || net->basis_[1].Range() != glm::dvec2(0., 1.)) {
        return {};
    }
    const double end = net->basis_[0].Range().y;
    RimFace      face{std::move(sheet), {}};
    face.loop_.reserve(4);
    if (!Line(face, {0., 0.}, {end, 0.}, 0., end) || !Line(face, {end, 0.}, {end, 1.}, 0., 1.) ||
        !Line(face, {end, 1.}, {0., 1.}, 0., end) || !Line(face, {0., 1.}, {0., 0.}, 0., 1.)) {
        return {};
    }
    return face;
}

/**
 * @brief Expands the original rim's square bounding box by the planar sphere factor.
 * @param radius Radius before trimming.
 * @param height Stock length.
 * @param upper Selects the plane at axial height.
 * @param frame Stock placement.
 * @return Plane with the outward basis selected by the stitching operation.
 */
Surface RimFace::Cap(double radius, double height, bool upper, const PlaneForm& frame) {
    const double half   = 1.1 * std::sqrt(radius * radius + radius * radius);
    const auto   center = frame.origin_ + (upper ? height : 0.) * glm::cross(frame.du_, frame.dv_);
    const auto   du     = upper ? frame.dv_ : -frame.du_;
    const auto   dv     = upper ? -frame.du_ : frame.dv_;
    return Surface::Plane({center - half * du - half * dv, (2. * half) * du, (2. * half) * dv});
}

/**
 * @brief Assembles both oriented caps, the trimmed wall and each bevel loop.
 * @param radius Original radius.
 * @param height Original height.
 * @param lower Setback at the base.
 * @param upper Setback at the top.
 * @param frame Stock placement.
 * @return All support loops, absent if either cut fails or consumes the wall.
 */
std::optional<std::vector<RimFace>>
RimFace::Build(double radius, double height, double lower, double upper, const PlaneForm& frame) {
    const double top = height - upper;
    if (!(lower >= 0. && upper >= 0. && lower < top && (lower > 0. || upper > 0.))) {
        return {};
    }
    std::vector<RimFace>                faces(3 + (lower > 0.) + (upper > 0.));
    std::array<std::optional<Curve>, 2> contact;
    auto&                               wall = faces[1];
    std::size_t                         next = 3;
    for (bool high : {false, true}) {
        auto&      cap = faces[high ? 2 : 0];
        const auto cut = high ? upper : lower;
        if (cut == 0.) {
            continue;
        }
        auto trace = TraceChamferRim(radius, height, cut, high, frame);
        if (!trace) {
            return {};
        }
        wall.surface_ = std::move(trace->wall_);
        cap.surface_  = std::move(trace->cap_);
        auto bevel    = Bevel(std::move(trace->sheet_));
        if (!bevel) {
            return {};
        }
        faces[next++] = std::move(*bevel);
        auto reverse  = (high ? trace->wall_uv_ : trace->cap_uv_).ReversedChecked();
        if (!reverse) {
            return {};
        }
        cap.loop_.push_back(high ? std::move(trace->cap_uv_) : std::move(*reverse));
        contact[high] = high ? std::move(*reverse) : std::move(trace->wall_uv_);
    }
    const double length = wall.surface_.ControlNet()->basis_[0].Range().y;
    wall.loop_.reserve(4);
    for (bool high : {true, false}) {
        if (contact[high]) {
            wall.loop_.push_back(std::move(*contact[high]));
        } else {
            auto& cap          = faces[high ? 2 : 0];
            cap.surface_       = Cap(radius, height, high, frame);
            const double level = high ? height : 0.;
            if (!cap.surface_ || !Circle(cap, wall.surface_, radius, high) ||
                !Line(wall, {high ? length : 0., level}, {high ? 0. : length, level}, 0., length)) {
                return {};
            }
        }
        const double u = high ? 0. : length;
        if (!Line(wall, {u, high ? top : lower}, {u, high ? lower : top}, lower, top)) {
            return {};
        }
    }
    if (upper == 0.) {
        std::rotate(faces.begin(), faces.begin() + 1, faces.begin() + 3);
    }
    return faces;
}

}
