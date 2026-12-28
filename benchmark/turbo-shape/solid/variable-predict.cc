/**
 * @file variable-predict.cc
 * @brief Exercises both limiting supports against the pinned SMLib line clipper.
 */

#include "solid/blend/variable-predict.h"

#include <array>
#include <cmath>
#include <iostream>
#include <random>

#include <StdAfx.h>
#include <nurbs.h>
#include <SmExtent2d.h>

namespace {
using namespace XOS::TS::Solid::Detail;

/**
 * @brief Executes the two chart queries in StepSolve order.
 * @param rails Finite charts with in-domain starts.
 * @param step Signed trial parameter.
 * @return Native clipping decision and UV values for nonterminal trials.
 */
VariablePrediction Reference(const std::array<VariableRail, 2>& rails, double step) {
    VariablePrediction result{};
    result.step_ = step;
    std::array<SmExtent2d, 2> boxes;
    for (unsigned i = 0; i < 2; ++i) {
        const auto& r        = rails[i];
        boxes[i]             = SmExtent2d(r.low_.x, r.low_.y, r.high_.x, r.high_.y);
        const auto shortened = boxes[i].ClipLine2d(
            SmPoint2d(r.point_.x, r.point_.y), SmVector2d(r.rate_.x, r.rate_.y), result.step_);
        const auto magnitude = std::abs(result.step_);
        if (std::abs(shortened) < magnitude - SM_EFF_ZERO * magnitude ||
            shortened * result.step_ < 0.) {
            result.step_    = shortened;
            result.support_ = i;
        }
    }
    result.blocked_ = SM_IS_ZERO(result.step_) || result.step_ * step < 0.;
    if (!result.blocked_) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto& r = rails[i];
            const auto  point =
                SmPoint2d(r.point_.x, r.point_.y) + result.step_ * SmVector2d(r.rate_.x, r.rate_.y);
            const auto uv = boxes[i].ClampPoint2d(point);
            result.uv_[i] = {uv.x, uv.y};
        }
    }
    return result;
}
}

/**
 * @brief Compares positive and negative marches, ties and near-boundary starts.
 * @return Nonzero on numerical differences or missing second-support coverage.
 */
int main() {
    SmContext       context;
    std::mt19937_64 random(0x5eed035);
    const auto      sample = [&]() { return double(random() >> 11) * 0x1p-53; };
    std::cout << "group,cases,first,second,blocked,errors,zero_signs\n";
    for (unsigned group = 0; group < 5; ++group) {
        unsigned   first = 0, second = 0, blocked = 0, errors = 0, signs = 0;
        const auto compare = [&](double a, double b) {
            errors += !std::isfinite(a) || !std::isfinite(b) || a != b;
            signs += a == 0. && b == 0. && std::signbit(a) != std::signbit(b);
        };
        for (unsigned i = 0; i < 20000; ++i) {
            std::array<VariableRail, 2> rails;
            const auto                  step = (i % 2 ? -1. : 1.) * (sample() * 4. + .01);
            for (auto& r : rails) {
                r.low_   = {-sample(), -sample()};
                r.high_  = {sample() + .1, sample() + .1};
                r.point_ = r.low_ + (r.high_ - r.low_) * glm::dvec2(sample(), sample());
                r.rate_  = {sample() * 2. - 1., sample() * 2. - 1.};
            }
            switch (group) {
            case 1: rails[0].rate_ = {}; break;
            case 2: rails[1] = rails[0]; break;
            case 3: rails[1].point_.x = rails[1].low_.x + sample() * 3.e-12; break;
            case 4:
                rails[1].rate_.y =
                    (rails[1].high_.y - rails[1].point_.y + sample() * 2.e-10) / step;
                break;
            }
            const auto expected = Reference(rails, step);
            const auto actual   = PredictVariableStep(rails, step);
            first += expected.support_ == 0;
            second += expected.support_ == 1;
            blocked += expected.blocked_;
            if (!actual || actual->support_ != expected.support_ ||
                actual->blocked_ != expected.blocked_) {
                ++errors;
                continue;
            }
            compare(actual->step_, expected.step_);
            for (unsigned j = 0; j < 2 && !expected.blocked_; ++j) {
                compare(actual->uv_[j].x, expected.uv_[j].x);
                compare(actual->uv_[j].y, expected.uv_[j].y);
            }
        }
        std::cout << group << ",20000," << first << ',' << second << ',' << blocked << ',' << errors
                  << ',' << signs << '\n';
        if (errors || (group == 1 && !second)) {
            return 1;
        }
    }
}
