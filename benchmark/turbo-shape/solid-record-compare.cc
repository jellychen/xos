/**
 * @file solid-record-compare.cc
 * @brief Compares open sketch spans, exact records, trims and native SMLib ellipse nets.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#include <SmEllipse.h>
#include <nurbs.h>
#else
#include <solid/curve/record-curve.h>
#include <solid/sketch/profile.h>
#endif

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>

namespace {
using Row = std::array<double, 11>;

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Reads the homogeneous coefficients of an independently created SMLib arc.
 * @param row Shared inputs with the canonical interval already in degrees.
 */
void Evaluate(const Row& row) {
    const auto [k, x, y, z, r, w, t, u, v, lo, hi] = row;
    SmContext        context;
    SmAxis2Placement place(x, y, z, 1., 0., 0., 0., 1., 0.);
    SmExtent1d       range(lo, hi);
    SmEllipse*       raw = nullptr;
    const auto status    = SmEllipse::CreateCanonical(context, place, r, w, raw, &range, nullptr);
    std::unique_ptr<SmEllipse> ellipse(raw);
    if (status != SM_SUCCESS || !ellipse ||
        ellipse->EditParameterization(range, TRUE) != SM_SUCCESS) {
        std::cout << 0;
        return;
    }
    NL_INDEX   n, m;
    NL_DEGREE  degree;
    NL_CPOINT* poles = nullptr;
    NL_REAL*   knots = nullptr;
    N_CrvGetCPtsDegreeAndKnots(ellipse->GetGwNurbPointer(), &n, &poles, &degree, &m, &knots);
    std::cout << "1 3 " << static_cast<unsigned>(degree) << ' ' << n + 1 << ' ';
    for (NL_INDEX i = 0; i <= n; ++i) {
        const auto& h = poles[i];
        std::cout << h.x << ' ' << h.y << ' ' << h.z << ' ' << (h.w == NL_NOW ? 1. : h.w) << ' ';
    }
    for (NL_INDEX i = 0; i <= m; ++i) {
        std::cout << knots[i] << ' ';
    }
}
#else
using namespace XOS::TS::Solid;
using XYZ = glm::dvec3;

/**
 * @brief Prints the three coordinates in evaluation order.
 * @param p Position, direction or weighted control.
 */
void Write(XYZ p) {
    std::cout << p.x << ' ' << p.y << ' ' << p.z << ' ';
}

/**
 * @brief Emits every native parameter, including repeated knots.
 * @param piece A single bounded segment.
 */
void Write(const PlacedSegment& piece) {
    if (const auto* line = std::get_if<SpatialLine>(&piece)) {
        std::cout << "1 ";
        Write(line->front());
        Write(line->back());
    } else if (const auto* arc = std::get_if<SpatialArc>(&piece)) {
        std::cout << "2 ";
        Write(arc->center_);
        Write(arc->axis_);
        Write(arc->reference_);
        std::cout << arc->radius_ << ' ' << arc->start_ << ' ' << arc->end_ << ' ';
    } else {
        const auto& curve = std::get<Curve>(piece);
        std::cout << "3 " << curve.Space().Degree() << ' ' << curve.Controls().size() << ' ';
        for (const auto& h : curve.Controls()) {
            Write(XYZ(h));
            std::cout << h.w << ' ';
        }
        for (double knot : curve.Space().Knots()) {
            std::cout << knot << ' ';
        }
    }
}

/**
 * @brief Expands a single open segment without adding a closing chord.
 * @param row Shape and parameter inputs.
 */
void Sketch(const Row& row) {
    const auto [k, x, y, z, r, w, t, u, v, lo, hi] = row;
    std::array<glm::dvec2, 10> p;
    for (unsigned i = 0; i < p.size(); ++i) {
        p[i] = {x + i * r, y + i * i * w};
    }
    SketchSegment s = PlanarLine{p[0], p[1]};
    if (k == 1) {
        s = CircularArc{p[0], r, lo, hi - lo};
    }
    if (k == 2) {
        s = PlanarCubic{p[0], p[1], p[2], p[3]};
    }
    if (k == 3) {
        s = ConicSegment{p[0], p[1], p[2], w};
    }
    if (k == 4) {
        s = std::span(p).first(5 + static_cast<unsigned>(t * 6.));
    }
    if (auto spans = SegmentSpans(s)) {
        std::cout << spans->size() << ' ';
        for (const auto& span : *spans) {
            std::cout << span.size() << ' ';
            for (auto pnt : span) {
                Write(pnt);
            }
        }
    }
}

/**
 * @brief Replays record evaluation and preserves explicit missing outputs.
 * @param row Shape and parameter inputs.
 */
void Evaluate(const Row& row) {
    const auto [k, x, y, z, r, w, t, u, v, lo, hi] = row;
    if (k < 5) {
        Sketch(row);
        return;
    }
    const XYZ                     origin(x, y, z), dx(1., 0., 0.), dz(0., 0., 1.);
    const PlaneForm               frame{origin};
    const std::vector<double>     knots{0., 0., 0., 1., 1., 1.};
    const std::vector<glm::dvec4> poles{
        {      x + r,           y,            z, 1.},
        {(x + r) * w, (y + r) * w, (z + 1.) * w,  w},
        {          x,       y + r,       z + 2., 1.}
    };
    if (k < 12) {
        std::optional<RecordCurve> c;
        if (k == 5) {
            c = RecordCurve::Read(SpatialLine{origin, XYZ(x + r, y + r, z + 1.)});
        }
        if (k == 6) {
            c = RecordCurve::Read(std::vector<XYZ>{
                origin, {x + r,     y,      z},
                 {x + r, y + r, z + 1.},
                 {    x, y + r, z + 2.}
            });
        }
        if (k == 7) {
            c = RecordCurve::Circle(frame, r);
        }
        if (k == 8) {
            c = RecordCurve::Read(SpatialEllipse{
                frame, {r, w}
            });
        }
        if (k == 9) {
            c = RecordCurve::ReadSpline(knots, poles);
        }
        if (k >= 10) {
            auto leader = RecordCurve::Read(std::vector<XYZ>{
                {k == 10 && t > .1 ? x : x + r, y + .01, z + .02},
                {                        x + r,   y + r, z - .01}
            });
            auto a      = RecordSurface::Read(Surface::Plane(frame));
            auto b      = k == 10 ? RecordSurface::Read(Surface::Plane({origin, dx, dz}))
                                  : RecordSurface::Read(RecordAxis{RecordKind::CYLINDER, frame, r});
            c           = RecordCurve::Intersection(
                std::move(leader.value()), std::move(a.value()), std::move(b.value()));
        }
        if (auto p = c.value().Point(t)) {
            std::cout << "1 ";
            Write(*p);
        } else {
            std::cout << "0 ";
        }
        if (auto jet = c->Derivs(t)) {
            std::cout << "1 ";
            Write(jet->front());
            Write(jet->back());
        } else {
            std::cout << "0 ";
        }
        if (auto pieces = c->CurvePieces({lo, hi})) {
            std::cout << pieces->size() << ' ';
            for (const auto& piece : *pieces) {
                Write(piece);
            }
        } else {
            std::cout << "0 ";
        }
        return;
    }
    std::optional<RecordSurface> s;
    if (k == 12) {
        s = RecordSurface::PlaneThrough(origin, {x + r, y, z}, {x + w, y + 1., z + w});
    } else if (k <= 16) {
        s = RecordSurface::Read(RecordAxis{
            static_cast<RecordKind>(static_cast<int>(k) - 13), frame, r, std::tan(t), w, t});
    } else if (k == 17) {
        std::vector<std::vector<glm::dvec4>> rows(3);
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 2; ++j) {
                const double a = i == 1 ? w : 1.;
                rows[i].emplace_back((x + i) * a, (y + j) * a, (z + i * j * r) * a, a);
            }
        }
        s = RecordSurface::ReadSpline(
            {
                knots, std::vector<double>{0., 0., 1., 1.}
        },
            rows);
    } else {
        auto       curve = Curve::Create(Basis::Create(2, knots).value(), poles);
        glm::dmat4 matrix(1.);
        matrix[3].x = w;
        s           = RecordSurface::Read(
            Surface::Revolve({std::move(curve.value()), origin, dz, matrix, k == 19}));
    }
    const auto domain = s.value().Domain();
    for (int i = 0; i < 2; ++i) {
        const auto bounds = domain.range_[i].value_or(glm::dvec2(0.));
        std::cout << bounds.x << ' ' << bounds.y << ' ' << domain.period_[i] << ' ';
    }
    const glm::dvec2 uv(u, v);
    Write(s->Point(uv).value());
    const auto jet = s->Derivs(uv).value();
    Write(jet.point_);
    Write(jet.du_);
    Write(jet.dv_);
    if (auto ds = s->Partials(uv)) {
        for (unsigned i = 0; i < 5; ++i) {
            for (unsigned j = 0; j < 5 - i; ++j) {
                Write((*ds)[i][j]);
            }
        }
    }
    if (auto projected = s->Project(jet.point_, 1.e-7, uv)) {
        std::cout << projected->x << ' ' << projected->y;
    }
}

/**
 * @brief Checks malformed input and ownership after a copied projector outlives the source.
 * @return True if all failures are explicit and the surviving record can be projected.
 */

bool CheckRecords() {
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    if (RecordCurve::Read(std::vector<XYZ>{
            {0., 0., 0.}
    }) ||
        RecordCurve::Circle({}, -1.) || RecordCurve::ReadSpline({0., 1.}, {}) ||
        RecordCurve::Read(SpatialLine{XYZ(0.), XYZ(nan)}) ||
        RecordSurface::Read(RecordAxis{RecordKind::CYLINDER, {}, nan}) ||
        SegmentSpans(CircularArc{{}, 1., 0., nan})) {
        return false;
    }
    const std::vector<double>            knots{0., 0., 1., 1.};
    std::vector<std::vector<glm::dvec4>> rows{
        {{0., 0., 0., 1.}, {0., 1., 0., 1.}},
        {{1., 0., 0., 1.}}
    };
    if (RecordSurface::ReadSpline({knots, knots}, rows)) {
        return false;
    }
    rows[1].emplace_back(1., 1., 1., 1.);
    auto             source = RecordSurface::ReadSpline({knots, knots}, rows);
    const glm::dvec2 uv(.3, .7);
    const auto       point = source.value().Point(uv).value();
    if (!source->Project(point, 1.e-9) || source->Project(point, -1.) || source->Point({nan, 0.})) {
        return false;
    }
    auto copy = *source;
    source.reset();
    rows.clear();
    const auto projected = copy.Project(point, 1.e-9);
    const auto circle    = RecordCurve::Circle({}, 1.);
    return projected && glm::length(*projected - uv) < 1.e-8 && circle && !circle->Point(nan) &&
           !circle->CurvePieces({1., 1.}) && !circle->CurvePieces({0., 7.}) &&
           !RecordCurve::Intersection(*circle, copy, copy);
}
#endif
}

/**
 * @brief Reads a shape tag, placement, dimensions and query interval per row.
 * @return Zero on complete input.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
#ifndef TS_REFERENCE_SMLIB
    if (!CheckRecords()) {
        return 2;
    }
#endif
    Row row;
    while (std::cin >> row.front()) {
        for (unsigned i = 1; i < row.size(); ++i) {
            if (!(std::cin >> row[i])) {
                return 1;
            }
        }
        if (row[0] == 4. && !(row[6] >= 0. && row[6] < 1.)) {
            return 1;
        }
        Evaluate(row);
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 1;
}
