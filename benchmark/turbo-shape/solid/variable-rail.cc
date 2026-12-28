/**
 * @file variable-rail.cc
 * @brief Compares native projection candidates and selected rail segments.
 */

#include "variable-binary.h"
#include "solid/blend/variable-rail.h"

#include <algorithm>
#include <cmath>

namespace {
using namespace VariableTests;
using namespace XOS::TS::Solid;
using namespace XOS::TS::Solid::Detail;

/** @brief Computes the candidate set before consuming any reference values. */
void Check(unsigned model) {
    const auto side=Read<unsigned>();
    const auto tolerance=Read<double>();
    if(Read<unsigned>()!=1 || Read<unsigned>()!=1) {
        std::abort();
    }
    const glm::dvec3 a{Read<double>(),Read<double>(),Read<double>()};
    const glm::dvec3 b{Read<double>(),Read<double>(),Read<double>()};
    const auto curve=Profile();
    std::vector<XOS::TS::Solid::CurvePoint> solutions;
    const auto result=TrimVariableRail(curve,a,b,tolerance,&solutions);
    const auto count=Read<unsigned>();
    bool equal=count==solutions.size();
    for(unsigned i=0;i<count;++i) {
        const auto t=Read<double>(),d=Read<double>();
        equal=equal && t==solutions[i].parameter_ && d==solutions[i].distance_;
    }
    const glm::dvec2 interval{Read<double>(),Read<double>()};
    const auto expected=Profile();
    const bool knots=result && result->curve_.Space()==expected.Space();
    const bool poles=result && std::ranges::equal(result->curve_.Controls(),expected.Controls());
    std::printf("0x5EED03%u,%u,%u,%u,%zu,%d,%d,%d,%d,%d,%.17g,%.17g,%.17g,%.17g\n",
        1+model/1024,model%1024,side,count,solutions.size(),!equal,!result,
        !result||result->projected_!=interval,!knots,!poles,interval.x,interval.y,
        result?result->projected_.x:0.,result?result->projected_.y:0.);
}
}

int main() {
    unsigned models=0,tag=0,calls=0;
    std::puts("seed,id,rail,candidates,local,solution_diff,rejected,projection_diff,knot_diff,pole_diff,start,end,local_start,local_end");
    while(std::fread(&tag,sizeof(tag),1,stdin)==1) {
        if(tag==0) {
            if(VariableTests::Read<unsigned>()!=models%1024) {
                return 1;
            }
            ++models;
        } else if(tag==1 && models) {
            Check(models-1);
            ++calls;
        } else {
            return 1;
        }
    }
    return std::feof(stdin) && models==2048 && calls==8040?0:1;
}
