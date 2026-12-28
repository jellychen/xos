/**
 * @file variable-march-check.cc
 * @brief Checks the complete planar Newton branch without reference-library inputs.
 */

#include "variable-restore-check.h"
#include "solid/blend/variable-roll.h"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Detail;

/**
 * @brief Tests the two line domains, rail ordering and the nonzero second interval of case 885.
 */
void CheckOrder() {
    const VariableTrim trim{
        { 1.,       0.},
        {-1.,       0.},
        1., { 0.,       1.},
        { 1., 10. / 3.},
        false
    };
    const auto hit = trim.Project({1., .1173749045374522});
    if (!hit || hit->projected_ != 1. || hit->parameter_ != 1.) {
        throw std::runtime_error("885 initial trim rounded into the next interval");
    }
    VariableTrim line{
        {0., 0.},
        {1., 0.},
        2., {0., 2.},
        {1., 5.},
        false
    };
    const auto bounded = line.Project({-1., .25});
    line.reversed_     = true;
    const auto reverse = line.Project({-1., .25});
    if (!bounded || !reverse || bounded->projected_ != 1. || bounded->parameter_ != 0. ||
        reverse->projected_ != 5. || reverse->parameter_ != 6.) {
        throw std::runtime_error("incorrect analytic extrapolation");
    }
    const auto end = [](VariableEnd role, double x, double spine) {
        return VariableRailEnd{
            role, {{glm::dvec2(x, .25), glm::dvec2(1., .5)}, spine}
        };
    };
    std::array ends{
        end(VariableEnd::OPPOSITE, 1., 1.),
        end(VariableEnd::SAME, 1. + 1.e-14, 2.),
        end(VariableEnd::OPPOSITE, 3., 3.),
        end(VariableEnd::MATE, 2., 4.)};
    std::array<VariableConstraint, 4> ordered;
    if (OrderVariableEnds(line, 0, ends, ordered) != 2 || ordered[0].spine_ != 3. ||
        ordered[1].spine_ != 2. || ordered[1].uv_[0].x != 1.) {
        throw std::runtime_error("trim order or duplicate precedence changed");
    }
    ends[2].role_ = VariableEnd::EXTENDED;
    if (OrderVariableEnds(line, 0, ends, ordered) != 1 ||
        OrderVariableEnds(line, 2, ends, ordered)) {
        throw std::runtime_error("invalid support selection");
    }
    line.scale_ = 0.;
    if (OrderVariableEnds(line, 0, ends, ordered)) {
        throw std::runtime_error("singular trim accepted");
    }
    std::array<PlanarSupport, 2> planes{};
    planes[0].low_     = {-1., 2.};
    planes[0].high_    = {1., 6.};
    const auto domains = VariablePlaneDomains(planes, .5, 4.e-5);
    if (domains.rails_[0].low_ != glm::dvec2(-2., 0.) ||
        domains.rails_[0].high_ != glm::dvec2(2., 8.)) {
        throw std::runtime_error("asymmetric plane domain extension");
    }
}

/**
 * @brief Exercises the complete planar roll without native stations or launch data.
 * @param chain Two perpendicular support planes and their linear radius law.
 */
void CheckRoll(VariableIntersection chain) {
    const auto contact = [&](double t) {
        const double r = chain.signs_[0] * (.1 + .1 * (chain.reversed_ ? 1. - t : t));
        return VariableConstraint{
            {glm::dvec2(r, t), glm::dvec2(t, r)},
            t
        };
    };
    const VariableRailEnd first{VariableEnd::SAME, contact(.2)};
    const VariableRailEnd last{VariableEnd::OPPOSITE, contact(.8)};
    const VariableRailEnd mate{VariableEnd::MATE, {}};
    VariableRoll          roll{
        chain.original_,
        {{0., 0.}, {0., 1.}, 1., {0., 1.}, {0., 1.}, false},
        {last, first, mate, last},
        .5,
        4.e-5,
        .1,
        false,
        false
    };
    const auto curves = SolveVariableRoll(chain, roll);
    if (!curves) {
        throw std::runtime_error("analytic roll failed");
    }
    const auto interval = curves->center_.Space().Range();
    for (unsigned i = 0; i <= 16; ++i) {
        const double f      = i / 16.;
        const auto   t      = std::lerp(interval.x, interval.y, f);
        const auto   center = curves->center_.Point(t);
        const auto   a = curves->rails_[0].Point(t), b = curves->rails_[1].Point(t);
        const auto   expected = contact(.2 + .6 * f);
        const double r = expected.uv_[0].x, z = expected.spine_ * 10.;
        if (!center || !a || !b || glm::distance(*center, glm::dvec3(r, r, z)) > 1.e-8 ||
            glm::distance(*a, glm::dvec3(0., r, z)) > 1.e-8 ||
            glm::distance(*b, glm::dvec3(r, 0., z)) > 1.e-8) {
            throw std::runtime_error("incorrect analytic roll");
        }
    }
    roll.ends_ = {first, first, mate, mate};
    if (SolveVariableRoll(chain, roll)) {
        throw std::runtime_error("collapsed roll accepted");
    }
}

/**
 * @brief Checks marker ordering and termination against an analytic straight trace.
 * @param chain Independent planar solver state.
 * @param start Midpoint of the spine.
 * @param reverse Whether to reverse the radius law.
 * @param sign Signed displacement direction.
 * @param direction Trace orientation.
 */
void CheckMarkers(
    VariableIntersection chain,
    VariableCursor       start,
    bool                 reverse,
    double               sign,
    double               direction) {
    start.angle_         = std::numbers::pi / 2.;
    const auto tolerance = start.march_.tolerance_;
    const auto marker    = [&](double offset) {
        const double t = .5 + direction * offset;
        const double r = sign * (.1 + .1 * (reverse ? 1. - t : t));
        return VariableMarker{
            {r, r, 10. * t},
            -start.march_.tangent_, {glm::dvec2(r, t), glm::dvec2(t, r)},
            t
        };
    };
    const auto point = [&](double offset) {
        const auto hit = marker(offset);
        return VariableConstraint{hit.uv_, hit.spine_};
    };
    const std::array contacts{point(0.), point(.05), point(.05), point(.3)};
    const auto       prepare = [&](VariableIntersection& scratch, const auto& inputs, bool after) {
        VariableMarch march{};
        march.extension_ = start.march_.extension_;
        march.tolerance_ = tolerance;
        for (unsigned j = 0; j < 2; ++j) {
            march.rails_[j].low_  = start.march_.rails_[j].low_;
            march.rails_[j].high_ = start.march_.rails_[j].high_;
        }
        return PrepareVariableLaunch(
            scratch, march, inputs, start.march_.tangent_, tolerance, .1, true, after);
    };
    auto       scratch = chain;
    const auto initial = prepare(scratch, contacts, false);
    if (!initial || initial->through_.size() != 1 || !initial->end_ || !initial->extendBefore_ ||
        initial->seed_.direction_ != direction ||
        glm::distance(initial->seed_.current_.march_.center_, start.march_.center_) > 1.e-14 ||
        glm::distance(initial->seed_.current_.march_.tangent_, start.march_.tangent_) > 1.e-9) {
        throw std::runtime_error("incorrect initial contact");
    }
    const auto extended = prepare(scratch, contacts, true);
    if (!extended || extended->end_ || extended->through_.size() != 2) {
        throw std::runtime_error("incorrect duplicate through point handling");
    }
    const std::array back{point(.4), point(0.)};
    const auto       reversed = prepare(scratch, back, false);
    if (!reversed || !reversed->reversedAtBoundary_ || reversed->extendBefore_ ||
        reversed->seed_.direction_ != -direction ||
        glm::distance(reversed->seed_.current_.march_.tangent_, -start.march_.tangent_) > 1.e-8) {
        throw std::runtime_error("outward trace not reversed");
    }
    auto separated = contacts;
    separated.front().uv_[1].x += .001;
    if (prepare(scratch, separated, false) ||
        prepare(scratch, std::span(contacts).first(1), false)) {
        throw std::runtime_error("invalid launch accepted");
    }
    const auto     mid = marker(.2), end = marker(.3);
    VariableStride search{start, direction, .1, tolerance, false};
    auto           last   = start;
    unsigned       count  = 0;
    const auto     finish = WalkVariablePath(
        chain,
        search,
        {
            {&mid, 1},
            &end
    },
        [&](const VariableCursor& point) {
            const auto& expected = count == 0 ? mid : end;
            if (point.parameter_ <= last.parameter_ ||
                glm::distance(point.march_.center_, expected.center_) > 1.e-10) {
                throw std::runtime_error("unexpected committed station");
            }
            ++count;
            last = point;
        });
    if (finish != VariableFinish::END || count != 2) {
        throw std::runtime_error("missed through point or endpoint");
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto outside      = mid;
        outside.uv_[i].x  = 100.;
        const auto result = MatchVariableMarker(start, last, outside, tolerance);
        if (!result || result->test_ != (i == 0 ? MarkerTest::FIRST_UV : MarkerTest::SECOND_UV)) {
            throw std::runtime_error("marker chart filter failed");
        }
    }
    const auto check = [&](VariableLimits limits, VariableEvent event, bool done) {
        const auto result = TestVariablePoint(start, last, limits, tolerance);
        if (!result || result->event_ != event || result->done_ != done) {
            throw std::runtime_error("incorrect trace termination");
        }
    };
    const VariableStart candidates[] = {
        {mid, false},
        {mid,  true}
    };
    check({.through_ = &mid, .end_ = &mid}, VariableEvent::THROUGH, false);
    check({.starts_ = candidates}, VariableEvent::START, false);
    check({.first_ = &mid, .canClose_ = true}, VariableEvent::CLOSE, true);
    check({.extensionEnd_ = start.parameter_}, VariableEvent::EXTENSION, true);

    VariableStride freeTrace{start, direction, .1, tolerance, false};
    count               = 0;
    const auto boundary = WalkVariablePath(chain, freeTrace, {}, [&](const VariableCursor& point) {
        ++count;
        last = point;
    });
    if (boundary != VariableFinish::BOUNDARY || count != 1 ||
        std::abs(last.march_.center_.z - (5. + 4. * direction)) > 1.e-9) {
        throw std::runtime_error("incorrect unconstrained boundary");
    }

    start.parameter_ = 0.;
    const VariableStride        seed{start, direction, .1, tolerance, false};
    std::vector<VariableCursor> route;
    const auto                  near = marker(.05);
    const VariablePath          targets{
        {&near, 1},
        &end
    };
    if (TraceVariableRoute(chain, initial->seed_, initial->Path(), initial->extendBefore_, route) !=
            VariableFinish::BOUNDARY ||
        route.size() != 4 || route.front().parameter_ != 0. ||
        glm::distance(route.front().march_.center_, marker(-.4).center_) > 1.e-9 ||
        glm::distance(route[1].march_.center_, start.march_.center_) > 1.e-10 ||
        glm::distance(route[2].march_.center_, near.center_) > 1.e-10 ||
        glm::distance(route.back().march_.center_, end.center_) > 1.e-10) {
        throw std::runtime_error("incorrect bidirectional assembly");
    }
    auto invalid          = route;
    invalid[1].parameter_ = 0.;
    if (BalanceVariableRoute(chain, invalid, direction)) {
        throw std::runtime_error("accepted duplicate station parameter");
    }
    if (!BalanceVariableRoute(chain, route, direction) || route.size() <= 4) {
        throw std::runtime_error("missed station insertion");
    }
    for (std::size_t i = 0; i < route.size(); ++i) {
        const auto& station   = route[i];
        const auto  reference = marker(direction * (station.spine_ - .5));
        if (glm::distance(station.march_.center_, reference.center_) > 1.e-9 ||
            glm::distance(station.march_.tangent_, start.march_.tangent_) > 1.e-8 ||
            glm::distance(station.march_.rails_[0].point_, reference.uv_[0]) > 1.e-9 ||
            glm::distance(station.march_.rails_[1].point_, reference.uv_[1]) > 1.e-9 ||
            (i && station.parameter_ <= route[i - 1].parameter_)) {
            throw std::runtime_error("invalid balanced station");
        }
    }
    const auto profiles = MakeVariableProfiles(chain.charts_, route);
    if (!profiles || profiles->center_.Controls().size() != 3 * route.size() - 2 ||
        MakeVariableProfiles(chain.charts_, invalid)) {
        throw std::runtime_error("invalid cubic profile construction");
    }
    for (std::size_t k = 0; k < profiles->center_.Controls().size(); ++k) {
        const auto center    = profiles->center_.Controls()[k];
        const auto reference = marker(direction * (center.z / 10. - .5));
        if (glm::distance(glm::dvec3(center), reference.center_) > 1.e-8 || center.w != 1.) {
            throw std::runtime_error("incorrect centerline pole");
        }
        for (unsigned j = 0; j < 2; ++j) {
            const auto uv      = profiles->uv_[j].Controls()[k];
            const auto rail    = profiles->rails_[j].Controls()[k];
            auto       contact = reference.center_;
            contact[j]         = 0.;
            if (glm::distance(glm::dvec2(uv), reference.uv_[j]) > 1.e-8 ||
                glm::distance(glm::dvec3(rail), contact) > 1.e-8 || uv.z != 0. || uv.w != 1. ||
                rail.w != 1.) {
                throw std::runtime_error("incorrect lifted pole");
            }
        }
    }
    auto trimmed          = std::vector<VariableCursor>{route.front(), route[1], route.back()};
    trimmed[1].parameter_ = trimmed.back().parameter_ * .99;
    if (!BalanceVariableRoute(chain, trimmed, direction) || trimmed.size() != 2 ||
        trimmed.back().spine_ != route.back().spine_) {
        throw std::runtime_error("incorrect terminal pruning");
    }
    CancelToken token;
    WorkScope   scope(token);
    token.Cancel();
    if (prepare(scratch, contacts, false)) {
        throw std::runtime_error("cancelled launch accepted");
    }
    if (TraceVariableRoute(chain, seed, targets, true, route) != VariableFinish::CANCELLED ||
        !route.empty()) {
        throw std::runtime_error("partial route survived cancellation");
    }
    VariableStride cancelled{start, direction, .1, tolerance, false};
    if (WalkVariablePath(chain, cancelled, {}, [&](const auto&) { ++count; }) !=
            VariableFinish::CANCELLED ||
        count != 1) {
        throw std::runtime_error("cancelled trace advanced");
    }
}

/**
 * @brief Checks a rising or falling linear radius between perpendicular planes.
 * @param reverse Whether the edge traverses the law backwards.
 * @param sign Inward or outward displacement on both planes.
 * @param step Signed distance from the midpoint to the trial Z plane.
 * @return Sum of the computed station coordinates for build comparisons.
 */
glm::dvec3 Check(bool reverse, double sign, double step) {
    const auto          line    = Basis::Uniform(1).value();
    const auto          spine   = Curve::FromEuclidean(
                                      line,
                                      {
                                          {0., 0.,  0., 1.},
                                          {0., 0., 10., 1.}
    })
                                      .value();
    const auto          profile = Curve::FromEuclidean(
                                      line,
                                      {
                                          {.1, 0., 0., 1.},
                                          {.2, 0., 0., 1.}
    })
                                      .value();
    const glm::dvec3    x{1., 0., 0.}, y{0., 1., 0.}, z{0., 0., 1.};
    const glm::dvec2    lo{-1., -1.}, hi{2., 2.};
    const PlanarSupport a{
        {},
        y, z, {1., 10.},
        {},
        {1., 1.}
    };
    const PlanarSupport b{
        {},
        z, x, {10., 1.},
        {},
        {1., 1.}
    };
    VariableIntersection chain{
        spine, {},
         VariableLaw(profile), {0., 1.},
         {0., 1.},
         reverse, {a, b},
         {sign, sign},
         1.e-12
    };
    if (step == 1.) {
        CheckRoll(chain);
    }
    const double       r = sign * .15;
    const VariableRail first{
        { r, .5},
        {0., .1},
        lo, hi
    };
    const VariableRail second{
        {.5,  r},
        {.1, 0.},
        lo, hi
    };
    VariableMarch march{
        {first, second},
        {r, r, 5.},
        z, step, r, .5, 4.e-5
    };
    const auto trial = march.Advance(chain);
    if (!trial || !trial->accepted_) {
        throw std::runtime_error("missing planar solution");
    }
    const auto       points = chain.OffsetPoints(*trial);
    const double     t      = .5 + .1 * step;
    const double     radius = sign * (.1 + .1 * (reverse ? 1. - t : t));
    const glm::dvec3 expected{radius, radius, 5. + step};
    if (!points || glm::distance((*points)[0], expected) > 1.e-12 ||
        glm::distance((*points)[1], expected) > 1.e-12 ||
        std::abs(trial->parameters_[4] - t) > 1.e-12) {
        throw std::runtime_error("wrong planar station");
    }
    /* Clip halfway to the requested plane, first at constant V, then at constant U. */
    for (unsigned side = 0; side < 2; ++side) {
        auto         rails = march.rails_;
        auto&        limit = step > 0. ? rails[side].high_ : rails[side].low_;
        const double cut   = .5 + .05 * step;
        limit[1 - side]    = cut;
        auto       local   = chain;
        const auto hit     = IntersectVariableBoundary(local, rails, step, .5, march.tolerance_);
        if (!hit || !hit->solution_.accepted_ || hit->deviation_ > 1.e-12 ||
            std::abs(hit->solution_.parameters_[4] - cut) > 1.e-12) {
            throw std::runtime_error("missing clipped station");
        }
        const double     offset = sign * (.1 + .1 * (reverse ? 1. - cut : cut));
        const glm::dvec3 center{offset, offset, 10. * cut};
        const auto       pair = local.OffsetPoints(hit->solution_);
        if (!pair || glm::distance((*pair)[0], center) > 1.e-12 ||
            glm::distance((*pair)[1], center) > 1.e-12 ||
            std::abs(hit->step_ - std::copysign(std::hypot(.5 * step, 10. * (offset - r)), step)) >
                1.e-12) {
            throw std::runtime_error("wrong boundary geometry or step");
        }
    }
    /* A constant U on the first support is parallel to the second plane. */
    auto parallel       = march.rails_;
    parallel[0].rate_   = {std::copysign(1., step), 0.};
    parallel[0].high_.x = r + .01;
    const auto miss     = IntersectVariableBoundary(chain, parallel, step, .5, march.tolerance_);
    if (!miss || miss->solution_.accepted_ || miss->deviation_ < .009 ||
        IntersectVariableBoundary(chain, parallel, step, .5, 0.) ||
        IntersectVariableBoundary(chain, march.rails_, step, .5, march.tolerance_)) {
        throw std::runtime_error("invalid boundary classification");
    }
    /* A parallel boundary can miss while the original trial plane has an interior root. */
    auto fallback              = march;
    fallback.rails_            = parallel;
    fallback.rails_[0].high_.x = r + .05;
    auto       scratch         = chain;
    double     distance        = 0.;
    bool       retried         = false;
    const auto recovered       = fallback.Step(
        scratch, .5, distance, [&](const auto&, const auto& guess, bool direct, double) {
            retried = guess.support_.has_value() && !guess.blocked_ && !direct;
        });
    if (!recovered || !recovered->accepted_ || !retried || distance != step ||
        std::abs(recovered->parameters_[4] - t) > 1.e-12) {
        throw std::runtime_error("failed to recover an interior station");
    }
    const auto both = scratch.OffsetPoints(*recovered);
    if (!both || glm::distance((*both)[0], expected) > 1.e-12 ||
        glm::distance((*both)[1], expected) > 1.e-12) {
        throw std::runtime_error("stale offset after boundary fallback");
    }
    /* Rebuild from UV and the law without providing the expected velocities. */
    auto probe                 = march;
    probe.step_                = 1.e-5;
    const double     direction = std::copysign(1., step);
    const double     slope     = sign * (reverse ? -.01 : .01);
    const auto       velocity  = direction * glm::normalize(glm::dvec3{slope, slope, 1.});
    const glm::dvec2 du{velocity.y, .1 * velocity.z}, dv{.1 * velocity.z, velocity.x};
    for (int end = -1; end <= 1; ++end) {
        auto local = chain;
        auto input = probe;
        if (end < 0) {
            input.rails_[0].low_.y = .5;
        } else if (end > 0) {
            input.rails_[1].high_.x = .5;
        }
        unsigned   attempts = 0;
        const auto station  = EvaluateVariableCrossing(
            local, input, .5, direction, [&](const auto&, const auto&, bool, double) {
                ++attempts;
            });
        const bool forward = end * direction <= 0, backward = end * direction >= 0;
        if (!station || station->forward_.has_value() != forward ||
            station->backward_.has_value() != backward || attempts != (forward ? 2u : 3u) ||
            station->distance_ != (end == 0 ? 2.e-5 : 1.e-5) ||
            std::abs(station->angle_ - std::numbers::pi / 2.) > 1.e-12 ||
            glm::distance(station->tangent_, velocity) > 1.e-9 ||
            glm::distance(station->rates_[0], du) > 1.e-9 ||
            glm::distance(station->rates_[1], dv) > 1.e-9) {
            throw std::runtime_error("incorrect regular or one-sided station");
        }
    }
    auto invalid       = chain;
    invalid.charts_[1] = invalid.charts_[0];
    if (EvaluateVariableCrossing(invalid, probe, .5, direction) ||
        EvaluateVariableCrossing(chain, probe, .5, 0.)) {
        throw std::runtime_error("singular station accepted");
    }
    probe.rails_[0].low_.y = probe.rails_[0].high_.y = .5;
    if (EvaluateVariableCrossing(chain, probe, .5, direction)) {
        throw std::runtime_error("blocked station accepted");
    }
    /* Grow a straight trace up to a boundary, then snap back to an interior station. */
    VariableCursor start{march, .5, 2.};
    auto&          path    = start.march_;
    path.step_             = 0.;
    path.tangent_          = velocity;
    path.rails_[0].rate_   = du;
    path.rails_[1].rate_   = dv;
    path.rails_[0].low_.y  = .1;
    path.rails_[0].high_.y = .9;
    CheckMarkers(chain, start, reverse, sign, direction);
    auto           state = chain;
    VariableStride search{start, direction, .1, march.tolerance_, false};
    double         request  = 100. * march.tolerance_;
    unsigned       attempts = 0;
    for (;;) {
        if (++attempts > 32) {
            throw std::runtime_error("unbounded step growth");
        }
        const auto candidate = search.Trial(state);
        if (!candidate || !candidate->accepted_ || candidate->deviation_ > 1.e-12) {
            throw std::runtime_error("linear span rejected");
        }
        if (!candidate->clipped_) {
            if (search.phase_ != VariableSearch::GROW || candidate->distance_ != request ||
                search.current_.parameter_ != start.parameter_) {
                throw std::runtime_error("prematurely committed growth trial");
            }
            request *= 1.5;
            continue;
        }
        const auto end = .5 + .4 * direction;
        if (search.phase_ != VariableSearch::INITIAL ||
            std::abs(search.current_.spine_ - end) > 1.e-11 ||
            search.current_.march_.step_ != request) {
            throw std::runtime_error("wrong clipped endpoint");
        }
        start.march_.step_      = request;
        const auto       mid    = .5 + .2 * direction;
        const auto       offset = sign * (.1 + .1 * (reverse ? 1. - mid : mid));
        const std::array uv{
            glm::dvec2{offset,    mid},
            glm::dvec2{   mid, offset}
        };
        if (!search.Snap(state, start, candidate->next_, uv, mid, true) ||
            std::abs(search.current_.parameter_ - (start.parameter_ + .5 * candidate->distance_)) >
                1.e-11 ||
            search.current_.spine_ != mid || !search.through_) {
            throw std::runtime_error("incorrect through-point replacement");
        }
        const auto next = search.Trial(state);
        if (!next || !next->accepted_ || !next->clipped_ ||
            std::abs(search.current_.spine_ - end) > 1.e-11 || search.through_) {
            throw std::runtime_error("failed to continue past a through point");
        }
        break;
    }
    auto reject                = start;
    reject.march_.step_        = .1;
    reject.march_.tangent_     = direction * z;
    auto           independent = chain;
    VariableStride shrink{reject, direction, .001, march.tolerance_, false};
    const auto     bad = shrink.Trial(independent);
    if (!bad || bad->accepted_ || !bad->evaluated_ || shrink.phase_ != VariableSearch::SHRINK ||
        shrink.current_.march_.step_ != .1 / 1.5 ||
        shrink.current_.parameter_ != start.parameter_) {
        throw std::runtime_error("angle rejection did not shrink");
    }
    VariableStride restore{
        reject, direction, .001, march.tolerance_, false, VariableSearch::GROW, 2.};
    if (!restore.Trial(independent) || restore.phase_ != VariableSearch::RESTORE ||
        restore.current_.march_.step_ != .1 / 1.5 || !restore.Trial(independent) ||
        restore.phase_ != VariableSearch::STOP || restore.Trial(independent)) {
        throw std::runtime_error("failed restoration did not stop");
    }
    march.step_ = 0.;
    if (march.Advance(chain) || chain.OffsetPoints(VariableSolution{}) ||
        chain.OffsetPoint(2, {}, 1.) ||
        chain.OffsetPoint(0, {}, std::numeric_limits<double>::infinity())) {
        throw std::runtime_error("invalid state accepted");
    }
    return (*points)[0] + (*points)[1];
}

}

/**
 * @brief Compares exact linear-law stations for both directions and both offset signs.
 * @return Zero on successful validation.
 */
int main() {
    CheckRejectedRestore();
    CheckOrder();
    glm::dvec3 sum{};
    for (bool reversed : {false, true}) {
        for (double sign : {-1., 1.}) {
            for (int i = -64; i <= 64; ++i) {
                if (i) {
                    sum += Check(reversed, sign, double(i) / 16.);
                }
            }
        }
    }
    std::cout << std::hexfloat << sum.x << ' ' << sum.y << ' ' << sum.z << '\n';
}
