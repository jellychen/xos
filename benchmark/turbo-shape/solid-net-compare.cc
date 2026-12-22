/**
 * @file solid-net-compare.cc
 * @brief Replays exact control nets and diagnostic fields against isolated upstream binaries.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineSurface.h>
#else
#include <solid/solid.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace {
/**
 * @brief Emits a group of numeric fields with separate tokens.
 * @param values Scalar fields.
 */
template <class... Values>
void Write(Values... values) {
    ((std::cout << values << ' '), ...);
}

#ifndef TS_REFERENCE_SMLIB
using namespace XOS::TS::Solid;
using Point = glm::dvec3;

/**
 * @brief Prints all read metadata, crease samples, near pairs and knot findings.
 * @param check Net diagnostics in record order.
 */
void Report(const NetCheck& check) {
    const auto& n = check.net_;
    Write(n.count_[0], n.count_[1], n.rational_);
    for (std::size_t i = 0; i < n.points_.size(); ++i) {
        const auto& p = n.points_[i];
        Write(p.x, p.y, p.z, n.rational_ ? n.weights_[i] : 1.);
    }
    Write('|');
    for (unsigned d = 0; d < 2; ++d) {
        Write(n.degree_[d], n.clamped_[d], n.periodic_[d], n.domain_[d].x, n.domain_[d].y);
        for (double k : n.knots_[d]) {
            Write(k);
        }
    }
    Write(n.ties_.size());
    for (const auto& group : n.ties_) {
        Write(group.size());
        for (const auto& id : group) {
            Write(id[0], id[1]);
        }
    }
    Write(
        '|',
        check.spacing_,
        check.near_limit_,
        check.crease_limit_,
        check.near_truncated_,
        check.near_.size());
    for (const auto& a : check.near_) {
        Write(
            a.a_[0],
            a.a_[1],
            a.b_[0],
            a.b_[1],
            a.distance_,
            a.midpoint_.x,
            a.midpoint_.y,
            a.midpoint_.z,
            a.join_bound_.value_or(-1.));
    }
    Write('|', check.creases_.size());
    for (const auto& r : check.creases_) {
        Write(
            r.direction_,
            r.lines_[0],
            r.lines_[1],
            r.run_[0],
            r.run_[1],
            r.turns_,
            r.parameter_,
            r.multiplicity_,
            r.midpoint_.x,
            r.midpoint_.y,
            r.midpoint_.z,
            static_cast<unsigned>(r.trend_),
            r.start_,
            r.end_);
        if (r.hard_) {
            Write((*r.hard_)[0], (*r.hard_)[1]);
        } else {
            Write(-1, -1);
        }
        Write(r.gaps_.size());
        for (const auto& g : r.gaps_) {
            Write(g.index_, g.position_, g.gap_);
        }
        Write(r.outliers_.size());
        for (const auto& o : r.outliers_) {
            Write(
                o.index_,
                o.point_[0],
                o.point_[1],
                o.gap_,
                o.law_gap_,
                o.off_,
                o.along_,
                o.across_,
                o.along_run_);
        }
    }
    const auto& k = check.knots_;
    Write('|', static_cast<unsigned>(k.status_));
    if (k.status_ == KnotStatus::REMOVABLE) {
        Write(k.count_[0], k.count_[1], k.bound_);
        for (const auto& group : k.removed_) {
            Write(group.size());
            for (const auto& [value, count] : group) {
                Write(value, count);
            }
        }
    }
}

/**
 * @brief Checks each accepted reduction against independent point evaluations.
 * @param surface Original tensor.
 * @param check Reported bound and removed counts.
 * @param tolerance Requested maximum model distance.
 * @return True when the reduced patch respects the bound at all sampled locations.
 */
bool Verify(const Surface& surface, const NetCheck& check, double tolerance) {
    if (check.knots_.status_ != KnotStatus::REMOVABLE) {
        return true;
    }
    const auto  reduced = surface.RemoveKnots(tolerance);
    const auto* net     = reduced.ControlNet();
    if (!net || check.knots_.bound_ > tolerance) {
        return false;
    }
    for (unsigned d = 0; d < 2; ++d) {
        auto count = net->basis_[d].Count();
        if (count != check.knots_.count_[d]) {
            return false;
        }
        for (const auto& entry : check.knots_.removed_[d]) {
            count += entry.second;
        }
        if (count != check.net_.count_[d]) {
            return false;
        }
    }
    const auto& range = check.net_.domain_;
    for (unsigned i = 0; i < 7; ++i) {
        for (unsigned j = 0; j < 7; ++j) {
            const auto u = std::lerp(range[0].x, range[0].y, i / 6.);
            const auto v = std::lerp(range[1].x, range[1].y, j / 6.);
            const auto a = surface.Point(u, v), b = reduced.Point(u, v);
            if (!a || !b) {
                return false;
            }
            const double roundoff =
                128. * std::numeric_limits<double>::epsilon() * std::max(1., glm::length(*a));
            if (!(glm::distance(*a, *b) <= check.knots_.bound_ + roundoff)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Builds a tensor roof whose four edges are shared with planar walls.
 * @param lift Height of the middle control above the flat roof.
 * @return Closed body or a failed construction.
 */
Body Roof(double lift) {
    const std::array<Point, 8> p{
        {{0., 0., 0.},
         {2., 0., 0.},
         {2., 2., 0.},
         {0., 2., 0.},
         {0., 0., 1.},
         {2., 0., 1.},
         {2., 2., 1.},
         {0., 2., 1.}}
    };
    constexpr unsigned rings[][4] = {
        {0, 3, 2, 1},
        {0, 1, 5, 4},
        {1, 2, 6, 5},
        {2, 3, 7, 6},
        {3, 0, 4, 7}
    };
    std::vector<TrimmedFace> faces;
    for (const auto& r : rings) {
        const auto o = p[r[0]];
        faces.push_back({
            Surface::Plane({o, p[r[1]] - o, p[r[3]] - o}
            ), false, {r[0], r[1], r[2], r[3]},
            {}
        });
    }
    std::array<Point, 9> points;
    for (unsigned i = 0; i < 9; ++i) {
        points[i] = {double(i % 3), double(i / 3), i == 4 ? 1. + lift : 1.};
    }
    faces.push_back({
        Bezier(3, 3, points), false, {4, 5, 6, 7},
            {}
    });
    return Body::FromPatches(p, faces);
}

/**
 * @brief Exercises exact body reads, snapshot independence and rejection boundaries.
 * @return True when the shared sides and history remain valid.
 */
bool Bodies() {
    const auto                      linear = Basis::Uniform(1).value();
    const std::array<glm::dvec4, 4> singular{
        {{0., 0., 0., 1.}, {1., 0., 0., 1.}, {0., 1., 0., 0.}, {1., 1., 0., 1.}}
    };
    const auto invalid = Surface::Nurbs(linear, linear, singular);
    if (!invalid || ControlNets::Read(invalid).status_ != NetStatus::UNREADABLE) {
        return false;
    }
    const auto              grid = Basis::Uniform(1, 256).value();
    std::vector<glm::dvec4> points(65536);
    for (unsigned i = 0; i < points.size(); ++i) {
        points[i] = {double(i % 256), double(i / 256), 0., 1.};
    }
    const auto large = Surface::Nurbs(grid, grid, points);
    if (ControlNets::Read(large, 65535).status_ != NetStatus::TOO_LARGE) {
        return false;
    }
    const auto full = ControlNets::Check(large, 0.);
    if (!full.net_ || full.spacing_ != 1. || !full.near_.empty() || !full.creases_.empty() ||
        full.net_.Point(255, 255) != Point(255., 255., 0.)) {
        return false;
    }
    const auto a = Roof(.125);
    if (!a) {
        return false;
    }
    const auto& surface = a.Shell().geometry_->surfaces_[5];
    Tensor      net     = *surface.ControlNet();
    net.controls_[4].z  = 1.25;
    const auto b        = a.WithSurface(5, Surface::Nurbs(Tensor(net)));
    net.controls_[1].z += .2;
    if (a.WithSurface(5, Surface::Nurbs(std::move(net))) || !a.Check()) {
        return false;
    }
    if (!a || !b || !a.Check() || !b.Check() || !a.Shell().IsClosedManifold() ||
        !b.Shell().IsClosedManifold()) {
        return false;
    }
    if (ControlNets::FaceNet({}, 0).status_ != NetStatus::NO_RECORD ||
        ControlNets::FaceNet(a, 6).status_ != NetStatus::NO_FACE ||
        ControlNets::FaceNet(a, 0).status_ != NetStatus::NOT_SPLINE ||
        ControlNets::FaceNet(a, 5, 8).status_ != NetStatus::TOO_LARGE ||
        ControlNets::FaceNet(a, 5, 9, -1.).status_ != NetStatus::UNREADABLE) {
        return false;
    }
    BodyHistory history;
    if (!history.Commit(a) || !history.Commit(b)) {
        return false;
    }
    const auto  check = ControlNets::CheckNet(history.Current(), 5, 1.e-8, 9);
    const auto& n     = check.net_;
    if (!n || n.Point(1, 1) != Point(1., 1., 1.25) || n.Point(3, 0) || n.Point(0, 3) ||
        n.editable_ != NetStatus::SUCCESS || !n.same_sense_.value_or(false)) {
        return false;
    }
    for (unsigned i = 0; i < 128; ++i) {
        if (!history.Undo()) {
            return false;
        }
        const auto old = ControlNets::FaceNet(history.Current(), 5);
        if (!old || old.Point(1, 1) != Point(1., 1., 1.125) || old.ties_ != n.ties_) {
            return false;
        }
        for (unsigned j = 0; j < 9; ++j) {
            if (j != 4 && old.points_[j] != n.points_[j]) {
                return false;
            }
        }
        if (!history.Redo() || ControlNets::FaceNet(history.Current(), 5).points_ != n.points_) {
            return false;
        }
    }
    return a.Check() && b.Check();
}
#endif
}

/**
 * @brief Reads complete knot vectors followed by U-major homogeneous controls.
 * @param argc Number of arguments.
 * @param argv Optional timing mode for in-memory checks.
 * @return Zero on a complete and valid replay.
 */
int main(int argc, char** argv) {
    const bool timing = argc == 2 && std::string_view(argv[1]) == "--time";
    if (argc != 1 && !timing) {
        return 1;
    }
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
#else
    if (!Bodies()) {
        return 2;
    }
#endif
    unsigned nu, nv, p, q;
    double   coincident, tolerance;
    while (std::cin >> nu) {
        if (!(std::cin >> nv >> p >> q >> coincident >> tolerance) || !p || !q || p > 16 ||
            q > 16 || nu <= p || nv <= q || nu > 65536 / nv) {
            return 3;
        }
        std::vector<double> u(nu + p + 1), v(nv + q + 1);
        for (auto& t : u) {
            std::cin >> t;
        }
        for (auto& t : v) {
            std::cin >> t;
        }
#ifdef TS_REFERENCE_SMLIB
        std::vector<NL_CPOINT>  net(nu * nv);
        std::vector<NL_CPOINT*> rows(nu);
        bool                    weighted = false;
        for (unsigned i = 0; i < nu; ++i) {
            rows[i] = net.data() + i * nv;
            for (unsigned j = 0; j < nv; ++j) {
                auto& h = rows[i][j];
                std::cin >> h.x >> h.y >> h.z >> h.w;
                weighted |= h.w != 1.;
            }
        }
        if (!weighted) {
            for (auto& h : net) {
                h.w = NL_NOW;
            }
        }
        if (!std::cin) {
            return 4;
        }
        const std::unique_ptr<SmBSplineSurface> patch(new (context) SmBSplineSurface(
            nu - 1, nv - 1, p, q, u.size() - 1, v.size() - 1, rows.data(), u.data(), v.data()));
        ULONG                                   width = 0, height = 0;
        SmTArray<SmPoint3d>                     points;
        SmTArray<double>                        weights;
        if (patch->GetControlPointNet(width, height, points, weights) != SM_SUCCESS ||
            width != nu || height != nv || points.GetSize() != nu * nv ||
            weights.GetSize() != (weighted ? nu * nv : 0)) {
            return 5;
        }
        Write(width, height, weighted);
        for (ULONG i = 0; i < points.GetSize(); ++i) {
            const auto& a = points[i];
            Write(a.x, a.y, a.z, weighted ? weights[i] : 1.);
        }
#else
        std::vector<glm::dvec4> controls(nu * nv);
        for (unsigned i = 0; i < nu; ++i) {
            for (unsigned j = 0; j < nv; ++j) {
                auto& h = controls[i + nu * j];
                std::cin >> h.x >> h.y >> h.z >> h.w;
            }
        }
        if (!std::cin) {
            return 4;
        }
        const auto surface = Surface::Nurbs(Tensor{
            {Basis::Adopt(p, std::move(u)).value(), Basis::Adopt(q, std::move(v)).value()},
            std::move(controls)
        });
        if (timing) {
            using Clock          = std::chrono::steady_clock;
            const auto* original = surface.ControlNet();
            if (!original) {
                return 5;
            }
            std::size_t seen  = 0;
            const auto  start = Clock::now();
            for (unsigned pass = 0; pass < 8; ++pass) {
                const auto copy   = Surface::Nurbs(Tensor(*original));
                const auto result = ControlNets::Check(copy, tolerance, 65536, coincident);
                seen += result.net_.points_.size() + result.near_.size() + result.creases_.size();
            }
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
            std::cout << elapsed.count() << ' ' << seen << '\n';
            continue;
        }
        const auto check = ControlNets::Check(surface, tolerance, 65536, coincident);
        if (!check.net_) {
            return 5;
        }
        if (!Verify(surface, check, tolerance)) {
            return 7;
        }
        Report(check);
#endif
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 6;
}
