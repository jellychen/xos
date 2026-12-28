/** Reproduce direct Solid calls separately from the Sr3D preview and replay paths. */
#pragma once
#include "app/sr3d/model/surface/exact.h"
#include "solid/blend/blend.h"
#include "solid/blend/curvature-section.h"
#include "solid/held/held-kernel.h"
#include "solid/offset/offset.h"
#include "solid/split/split.h"
#include <iomanip>
#include <iostream>
#include <numbers>

namespace XOS::Sr3d::Detail {
inline int AuditConicFillets() {
    auto start = NewSurface();
    if (!start) {
        return 2;
    }
    const auto& model = *start->surface_;
    const auto& box   = std::get<CAD::Body>(model.exact_->shapes_.at(0));
    auto        held  = CAD::HeldKernel::Hold(box);
    if (!held) {
        return 2;
    }
    unsigned scaleFailures = 0;
    std::cerr << std::setprecision(14);
    for (double scale : {.1, 1., 10., 100.}) {
        auto stock  = CAD::Box(glm::dvec3(40. * scale), glm::dvec3(-20. * scale));
        auto target = CAD::HeldKernel::Hold(stock);
        if (!target) {
            return 2;
        }
        const auto pick = std::array{stock.Shell().EdgePoint(0, .5).value()};
        std::cerr << "scale " << scale;
        for (bool flip : {false, true}) {
            for (const auto sides : {glm::dvec2(5., .001), glm::dvec2(.001, 5.)}) {
                const auto result =
                    CAD::HeldKernel::FilletTwoDistances(*target, pick, scale * sides, flip);
                const double normalized = !result ? -1.
                                          : !result->Native().Shell().IsClosedManifold()
                                              ? -2.
                                              : result->Native().Volume() / (scale * scale * scale);
                scaleFailures +=
                    !(std::abs(normalized - (64000. - .2 * (1. - std::numbers::pi / 4.))) < 1.e-5);
                std::cerr << ' ' << normalized;
            }
        }
        std::cerr << '\n';
    }
    unsigned rows = 0, nativeFailures = 0, editorFailures = 0;
    std::cout << "edge,a_mm,b_mm,expected_mm3,solid_mm3,sr3d_mm3,curvature_status\n"
              << std::setprecision(14);
    for (uint32_t edge = 0; edge < box.Counts().edges_; ++edge) {
        const auto pick = std::array{box.Shell().EdgePoint(edge, .5).value()};
        for (double length :
             {.001, .002, .003, .005, .01, .1, 1., 5., 10., 20., 30., 39., 39.999, 40.}) {
            for (const auto sides :
                 {glm::dvec2(length, 3.),
                  glm::dvec2(5., length),
                  glm::dvec2(3., length),
                  glm::dvec2(length, 5.)}) {
                auto       native = CAD::HeldKernel::FilletTwoDistances(*held, pick, sides);
                const auto raw    = CAD::Detail::CurvatureBlend(
                    box,
                    std::array{
                        CAD::EdgeBlend{edge, CAD::BlendKind::DISTANCES, sides.x, sides.y}
                });
                auto editor = EditSurface(
                    model,
                    {SurfaceTool::CONIC, SurfaceDomain::EDGE, 0, {edge}, 2, sides.x, sides.y});
                const double expected =
                    64000. - 40. * sides.x * sides.y * (1. - std::numbers::pi / 4.);
                const double a = !native ? -1.
                                 : native->Native().Shell().IsClosedManifold()
                                     ? native->Native().Volume()
                                     : -2.;
                const double b = !editor ? -1.
                                 : editor->surface_->pieces_.size() != 1 ||
                                         !std::get<CAD::Body>(editor->surface_->exact_->shapes_[0])
                                              .Shell()
                                              .IsClosedManifold()
                                     ? -2.
                                     : editor->surface_->pieces_[0].volume_;
                ++rows;
                nativeFailures += !raw || !raw.Shell().IsClosedManifold() ||
                                  !(std::abs(raw.Volume() - expected) < 1.e-5) ||
                                  !(std::abs(a - expected) < 1.e-5);
                editorFailures += !(std::abs(b - expected) < 1.e-5);
                std::cout << edge << ',' << sides.x << ',' << sides.y << ',' << expected << ',' << a
                          << ',' << b << ',' << int(raw.Status()) << '\n';
            }
        }
    }
    std::cerr << rows << "/672 cases, Solid differences " << nativeFailures
              << ", Sr3D differences " << editorFailures << '\n';
    std::cerr << "Scale differences " << scaleFailures << "/16\n";
    return rows != 672 || editorFailures ? 2 : (nativeFailures || scaleFailures) ? 1 : 0;
}

// A plane parallel to the fillet axis cuts the roll, its tangent rail,
// or a flat wall. Integrate the circular strip to check each part separately.
inline int AuditRollCuts() {
    auto start = NewSurface();
    if (!start) return 2;
    const auto& box = std::get<CAD::Body>(start->surface_->exact_->shapes_.at(0));
    const double total = 64000. - 1000. * (1. - std::numbers::pi / 4.);
    unsigned rows = 0, nativeFailures = 0, editorFailures = 0;
    std::cout << "edge,axis,position_mm,clearance_mm,expected_strip_mm3,solid_strip_mm3,sr3d_strip_mm3\n"
              << std::setprecision(14);
    for (uint32_t edge = 0; edge < 12; ++edge) {
        const auto mid = box.Shell().EdgePoint(edge, .5).value();
        auto round = CAD::Fillet(box, edge, 5.);
        auto edited = EditSurface(*start->surface_,
                                  {SurfaceTool::ROUND, SurfaceDomain::EDGE, 0, {edge}, 2, 5.});
        if (!round || !edited || !(std::abs(round.Volume() - total) < 1.e-5)) return 2;
        for (int i = 0; i < 3; ++i) {
            if (std::abs(mid[i]) < 19.) continue;
            glm::dvec3 u(0.), v(0.);
            u[(i + 1) % 3] = v[(i + 2) % 3] = 1.;
            const double sign = mid[i] > 0. ? 1. : -1.;
            for (double depth : {.5, 2., 4.5, 5., 6.}) {
                glm::dvec3 origin(0.);
                origin[i] = sign * (20. - depth);
                const double x = std::max(0., 5. - depth);
                const double sector = .5 * (25. * std::acos(x / 5.) - x * std::sqrt(25. - x * x));
                const double expected = 40. * (40. * depth - 5. * (5. - x) + sector);
                auto validate = [&](const CAD::Body& back, const CAD::Body& front) {
                    if (!back || !front || !back.Shell().IsClosedManifold() ||
                        !front.Shell().IsClosedManifold()) return -2.;
                    if (!(back.Centroid()[i] < origin[i] && front.Centroid()[i] > origin[i] &&
                          std::abs(back.Volume() + front.Volume() - total) < 1.e-5 &&
                          glm::distance((back.Volume() * back.Centroid() +
                                         front.Volume() * front.Centroid()) / total,
                                        round.Centroid()) < 1.e-7)) return -3.;
                    const auto& strip = sign > 0. ? front : back;
                    const auto& rest = sign > 0. ? back : front;
                    auto walls = [](const CAD::Body& fragment) {
                        int count = 0;
                        for (uint32_t f = 0; f < fragment.Counts().faces_; ++f) {
                            if (auto wall = fragment.ExactCylinderFace(f)) {
                                if (!(std::abs(wall->radius_ - 5.) < 1.e-7)) return -1;
                                ++count;
                            }
                        }
                        return count;
                    };
                    // A tangent or deeper cut leaves the entire roll in the strip.
                    if (walls(strip) != 1 || walls(rest) != (depth < 5. ? 1 : 0)) return -4.;
                    return strip.Volume();
                };
                auto pair = CAD::SplitBody(round, {origin, u, v});
                double native = -1., editor = -1.;
                if (pair && pair->back_.size() == 1 && pair->front_.size() == 1)
                    native = validate(pair->back_[0], pair->front_[0]);
                if (native > 0.) {
                    auto reverse = CAD::SplitBody(round, {origin, v, u});
                    if (!reverse || reverse->back_.size() != 1 || reverse->front_.size() != 1 ||
                        !(std::abs(validate(reverse->front_[0], reverse->back_[0]) - expected) < 1.e-5))
                        native = -5.;
                }
                auto result = EditSurface(*edited->surface_,
                    {SurfaceTool::SLICE, SurfaceDomain::BODY, 0, {0}, i, origin[i] - round.Centroid()[i]});
                if (result && result->surface_->exact_->shapes_.size() == 2) {
                    const auto& shapes = result->surface_->exact_->shapes_;
                    const auto& a = std::get<CAD::Body>(shapes[0]);
                    const auto& b = std::get<CAD::Body>(shapes[1]);
                    editor = a.Centroid()[i] < b.Centroid()[i] ? validate(a,b) : validate(b,a);
                }
                ++rows;
                nativeFailures += !(std::abs(native - expected) < 1.e-5);
                editorFailures += !(std::abs(editor - expected) < 1.e-5);
                std::cout << edge << ',' << i << ',' << origin[i] << ',' << depth << ','
                          << expected << ',' << native << ',' << editor << '\n';
            }
        }
    }
    std::cerr << rows << "/120 cases, Solid differences " << nativeFailures
              << ", Sr3D differences " << editorFailures << '\n';
    return rows != 120 || editorFailures ? 2 : nativeFailures ? 1 : 0;
}

// A bisector through the roll axis divides the profile by symmetry. For a
// tilted transverse cut the axial depth is affine over the full profile,
// so its mean is exactly the depth through the area centroid.
inline int AuditObliqueCuts() {
    auto start = NewSurface();
    if (!start) return 2;
    const auto& box = std::get<CAD::Body>(start->surface_->exact_->shapes_[0]);
    const double area = 1600. - 25. * (1. - std::numbers::pi / 4.);
    unsigned rows = 0, nativeFailures = 0, editorFailures = 0;
    std::cout << "edge,section,axial_offset_mm,expected_back_mm3,solid_back_mm3,sr3d_back_mm3\n"
              << std::setprecision(14);
    for (uint32_t edge = 0; edge < 12; ++edge) {
        auto edited = EditSurface(*start->surface_,
                                  {SurfaceTool::ROUND, SurfaceDomain::EDGE, 0, {edge}, 2, 5.});
        if (!edited) return 2;
        const auto& model = *edited->surface_->exact_;
        const auto& round = std::get<CAD::Body>(model.shapes_[0]);
        const auto mid = box.Shell().EdgePoint(edge, .5).value();
        const auto z = glm::abs(glm::normalize(box.Shell().EdgePoint(edge, 1.).value() - mid));
        const auto diag = glm::normalize(mid);
        const auto across = glm::cross(z, diag);
        for (int kind : {0, 1, 2}) {
            const auto n = kind == 0 ? across : glm::normalize(z + .25 * diag);
            const auto u = kind == 0 ? z : across;
            const double offset = kind == 2 ? 6. : 0.;
            const CAD::PlaneForm plane{round.Centroid() + offset * z, u, glm::cross(n, u)};
            const double expected = area * (20. + offset);
            auto validate = [&](const CAD::Body& back, const CAD::Body& front) {
                if (!back || !front || !back.Shell().IsClosedManifold() ||
                    !front.Shell().IsClosedManifold()) return -2.;
                if (!(glm::dot(back.Centroid() - plane.origin_, n) < 0. &&
                      glm::dot(front.Centroid() - plane.origin_, n) > 0. &&
                      std::abs(back.Volume() + front.Volume() - 40. * area) < 1.e-5 &&
                      glm::distance((back.Volume() * back.Centroid() +
                                     front.Volume() * front.Centroid()) / (40. * area),
                                    round.Centroid()) < 1.e-7)) return -3.;
                return back.Volume();
            };
            auto pair = CAD::SplitBody(round, plane);
            double native = -1., editor = -1.;
            if (pair && pair->back_.size() == 1 && pair->front_.size() == 1)
                native = validate(pair->back_[0], pair->front_[0]);
            auto copy = model;
            if (copy.Slice(0, plane) && copy.shapes_.size() == 2)
                editor = validate(std::get<CAD::Body>(copy.shapes_[0]),
                                  std::get<CAD::Body>(copy.shapes_[1]));
            ++rows;
            nativeFailures += !(std::abs(native - expected) < 1.e-5);
            editorFailures += !(std::abs(editor - expected) < 1.e-5);
            std::cout << edge << (kind ? ",tilt," : ",bisect,") << offset << ','
                      << expected << ',' << native << ',' << editor << '\n';
        }
    }
    std::cerr << rows << "/36 cases, Solid differences " << nativeFailures
              << ", Sr3D differences " << editorFailures << '\n';
    return rows != 36 || editorFailures ? 2 : nativeFailures ? 1 : 0;
}

inline int AuditSolidEdits() {
    using T    = SurfaceTool;
    using D    = SurfaceDomain;
    auto start = NewSurface();
    if (!start) {
        return 2;
    }
    auto body = [](const SurfaceVersion& version) -> const CAD::Body& {
        return std::get<CAD::Body>(version->surface_->exact_->shapes_.at(0));
    };
    const auto& box  = body(start);
    unsigned    rows = 0, nativeFailures = 0, editorFailures = 0;
    std::cout << "command,edge,axis_or_face,expected_mm3,solid_mm3,sr3d_mm3,solid_status\n"
              << std::setprecision(12);
    auto row = [&](const char* command,
                   unsigned    edge,
                   int         id,
                   double      expected,
                   double      native,
                   double      editor,
                   int         status) {
        std::cout << command << ',' << edge << ',' << id << ',' << expected << ',' << native << ','
                  << editor << ',' << status << '\n';
        ++rows;
        nativeFailures += !(std::abs(native - expected) < 1.e-5);
        editorFailures += !(std::abs(editor - expected) < 1.e-5);
    };
    auto volume = [](const CAD::Body& b) {
        return !b ? -1. : b.Shell().IsClosedManifold() ? b.Volume() : -2.;
    };
    auto sumVolumes = [&](const CAD::Body& a, const CAD::Body& b) {
        const auto first = volume(a), second = volume(b);
        return first > 0. && second > 0. ? first + second : -2.;
    };
    for (uint32_t edge = 0; edge < box.Counts().edges_; ++edge) {
        const auto round = CAD::BlendEdges(
            box,
            std::array{
                CAD::EdgeBlend{edge, CAD::BlendKind::ROUND, 5.}
        });
        const auto   fillet = EditSurface(*start->surface_, {T::ROUND, D::EDGE, 0, {edge}, 2, 5.});
        const double area   = 1600. - 25. * (1. - std::numbers::pi / 4.);
        row("round",
            edge,
            -1,
            40. * area,
            volume(round),
            fillet ? volume(body(fillet)) : -1.,
            int(round.Status()));
        if (!round || !fillet) {
            continue;
        }
        const auto a    = box.Shell().EdgePoint(edge, 0.).value();
        const auto b    = box.Shell().EdgePoint(edge, 1.).value();
        const auto axis = glm::normalize(b - a);
        for (uint32_t face = 0; face < round.Counts().faces_; ++face) {
            auto plane = FacePlane(round, face);
            if (!plane || std::abs(glm::dot(plane->normal_, axis)) < .9999) {
                continue;
            }
            const auto native = CAD::OffsetFaces(round, std::array<size_t, 1>{face}, 5.);
            const auto pushed =
                EditSurface(*fillet->surface_, {T::PUSH, D::FACE, 0, {face}, 2, 5.});
            const auto expectedCenter = round.Centroid() + 2.5 * plane->normal_;
            auto       pushedVolume   = [&](const CAD::Body& moved) {
                const auto v = volume(moved);
                return v > 0. && !(glm::distance(moved.Centroid(), expectedCenter) < 1.e-7) ? -3.
                                                                                                    : v;
            };
            row("push_cap",
                edge,
                face,
                45. * area,
                pushedVolume(native),
                pushed ? pushedVolume(body(pushed)) : -1.,
                int(native.Status()));
        }
        for (int i = 0; i < 3; ++i) {
            glm::dvec3 u(0.), v(0.);
            u[(i + 1) % 3] = v[(i + 2) % 3] = 1.;
            auto split                      = CAD::SplitBody(round, {round.Centroid(), u, v});
            auto result = EditSurface(*fillet->surface_, {T::SLICE, D::BODY, 0, {0}, i, 0.});
            // A transverse cut divides the sweep. Otherwise all removed
            // material lies on the side containing the original picked edge.
            const double position = round.Centroid()[i];
            const double low =
                std::abs(axis[i]) > .99
                    ? area * (20. + position)
                    : 1600. * (20. + position) - (a[i] < 0. ? 40. * (1600. - area) : 0.);
            auto combined = [&](const CAD::Body& first, const CAD::Body& second) {
                auto sum = sumVolumes(first, second);
                if (sum <= 0.) {
                    return sum;
                }
                const bool  ordered = first.Centroid()[i] < second.Centroid()[i];
                const auto& left    = ordered ? first : second;
                const auto& right   = ordered ? second : first;
                if (!(left.Centroid()[i] < position && right.Centroid()[i] > position &&
                      std::abs(left.Volume() - low) < 1.e-5 &&
                      std::abs(right.Volume() - (40. * area - low)) < 1.e-5)) {
                    return -3.;
                }
                return sum;
            };
            double n = -1., e = -1.;
            if (split && split->back_.size() == 1 && split->front_.size() == 1) {
                n = combined(split->back_.front(), split->front_.front());
            }
            if (result && result->surface_->pieces_.size() == 2) {
                e = combined(
                    body(result), std::get<CAD::Body>(result->surface_->exact_->shapes_[1]));
            }
            row("slice", edge, i, 40. * area, n, e, split ? 0 : -1);
        }
    }
    std::cerr << rows << "/72 cases, Solid differences " << nativeFailures << ", Sr3D differences "
              << editorFailures << '\n';
    if (rows != 72 || editorFailures) {
        return 2;
    }
    return nativeFailures ? 1 : 0;
}
}
