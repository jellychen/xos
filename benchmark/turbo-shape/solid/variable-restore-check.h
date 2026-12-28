/**
 * @file variable-restore-check.h
 * @brief Replays the last growth search before a rejected restoration in holdout 310.
 */

#ifndef TS_BENCHMARK_VARIABLE_RESTORE_CHECK_H
#define TS_BENCHMARK_VARIABLE_RESTORE_CHECK_H

#include "solid/blend/variable-stride.h"

#include <stdexcept>

namespace {

/**
 * @brief Starts at trial 165 with the accumulated spline and planar extensions.
 * @details Input 0x5EED032/310. Trial 168 must remain rejected even though TraceCurve
 * uses its geometry with the earlier parameter in the next iteration.
 */
void CheckRejectedRestore() {
    using namespace XOS::TS::Solid;
    using namespace XOS::TS::Solid::Detail;
    const auto           original = Curve::Adopt(
                                        Basis::Adopt(
                                            1,
                                            {
                                                0, 0, 1, 3.3333333333333335, 3.3333333333333335
    })
                                            .value(),
                                        {{0, 0, 0, 1}, {0, 0, 6, 1}, {0, 0, 20, 1}})
                                        .value();
    VariableIntersection chain{
        original,
        Curve::Adopt(
            Basis::Adopt(
                1,
                {-1270.5149814462243,
                  -1270.5149814462243,
                  -1072.2923259300001,
                  -562.7854347,
                  -294.62391300000002,
                  -153.48626999999999,
                  -79.203299999999999,
                  -40.106999999999999,
                  -19.530000000000001,
                  -8.7000000000000011,
                  -3,
                  0, 1,
                  3.3333333333333335, 3.3333333333333335}
                )
                .value(),
            {{0, 0, -7623.0898886773421, 1},
                  {0, 0, -6433.7539555799976, 1},
                  {0, 0, -3376.7126081999986, 1},
                  {0, 0, -1767.7434779999994, 1},
                  {0, 0, -920.91761999999972, 1},
                  {0, 0, -475.21979999999991, 1},
                  {0, 0, -240.64199999999997, 1},
                  {0, 0, -117.17999999999999, 1},
                  {0, 0, -52.200000000000003, 1},
                  {0, 0, -18, 1},
                  {0, 0, 0, 1},
                  {0, 0, 6, 1},
                  {0, 0, 20, 1}}
                )
            .value(),
        VariableLaw(
            Curve::Adopt(
                Basis::Adopt(
                    3,
                    {-678.65156597791724,
                  -678.65156597791724,
                  -678.65156597791724,
                  -678.65156597791724,
                  606.01424472940016, 606.01424472940016,
                  606.01424472940016, 606.01424472940016}
                )
                    .value(),
                {{-1096114750.6914091, 0, 0, 1},
                  {977095793.74215817, 0, 0, 1},
                  {-871000102.33365059, 0, 0, 1},
                  {776424470.24791479, 0, 0, 1}}
                )
                .value()),
        {0, 1},
        {0, 0.29999999999999999},
        false,
        {PlanarSupport{
             {0, 0, 6},
             {0, 0, -1},
             {1, 0, 0},
             {6, 20},
             {0, 0},
             {1, 1},
             {-1.5, -1.2142857142857144},
             {4, 3.7142857142857144},
             {{{-24.285714285714288, 0, 15},
               {74.285714285714292, 0, 15},
               {-24.285714285714288, 0, -18},
               {74.285714285714292, 0, -18}}}},
                  PlanarSupport{
             {0, -5.5563491861040468, -5.5563491861040468},
             {0, 0, 1},
             {0, 1, 0},
             {31.112698372208094, 31.112698372208094},
             {0, 0},
             {1, 1},
             {-1.5, -1.2142857142857144},
             {4, 3.7142857142857144},
             {{{0, -43.336054352356733, -52.22539674441618},
               {0, 110.00510191066888, -52.22539674441618},
               {0, -43.336054352356733, 118.89444430272833},
               {0, 110.00510191066888, 118.89444430272833}}}}},
        {-1, -1},
        1e-13,
        0.29950182139873505
    };
    VariableStride stride{
        {VariableMarch{
             {VariableRail{
                  {1.4999983467874485, 0.012675654711072581},
                  {0.037273829013170862, 0.034459828426464341},
                  {-0.5, -0.5},
                  {1.5, 1.5}},
              VariableRail{
                  {0.082164493570987221, 0.18673604618991349},
                  {-0.0071881574334548169, 0.022151616689889009},
                  {-0.5, -0.5},
                  {1.5, 1.5}}},
             {0.25351309422145363, 0.25351276993751526, -2.99999008072469},
             {0.68919656852928679, 0.68919656852928735, -0.22364297407902517},
             4.6935855457619067e-08,
             -0.29950182139873505,
             0.5,
             4.0000000000000003e-05},
         -0.49999834678744837,
         9.1080843335425712},
        1,
        0.3490658503988659,
        4.0000000000000003e-05,
        false,
        VariableSearch::GROW,
        9.1080843648331413
    };
    const auto start  = stride.current_.parameter_;
    const auto first  = stride.Trial(chain);
    const auto second = stride.Trial(chain);
    if (!first || !second || !first->accepted_ || !second->accepted_ ||
        stride.phase_ != VariableSearch::GROW || stride.previous_ != 9.1080844039463535) {
        throw std::runtime_error("holdout 310 failed before growth rejection");
    }
    const auto larger = stride.Trial(chain);
    if (!larger || larger->accepted_ || larger->angle_ <= stride.angleLimit_ ||
        stride.phase_ != VariableSearch::RESTORE) {
        throw std::runtime_error("holdout 310 did not restore the step");
    }
    const auto restored = stride.Trial(chain);
    if (!restored || restored->accepted_ || !restored->evaluated_ ||
        restored->distance_ != second->distance_ || restored->angle_ <= stride.angleLimit_ ||
        stride.phase_ != VariableSearch::STOP || stride.current_.parameter_ != start ||
        stride.Trial(chain)) {
        throw std::runtime_error("holdout 310 reused a rejected point");
    }
}

}

#endif
