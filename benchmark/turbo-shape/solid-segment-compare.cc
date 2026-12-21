/**
 * @file solid-segment-compare.cc
 * @brief Emits raw geometric parameters and segment contacts for two independent builds.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmGeomUtility.h>
#else
#include <solid/curve/segment-intersection.h>
#include <solid/datum/line.h>
#endif

#include <array>
#include <iostream>

/**
 * @brief Reads four XYZ positions and a tolerance as binary doubles.
 * @return Zero for complete input and successful writes.
 */
int main() {
#ifdef TS_REFERENCE_SMLIB
    SmContext context;
    using Point = SmPoint3d;
#else
    using namespace XOS::TS::Solid;
    using Point = glm::dvec3;
#endif
    std::array<double, 13> input;
    while (std::cin.read(reinterpret_cast<char*>(input.data()), sizeof(input))) {
        const auto point = [&](unsigned i) { return Point(input[i], input[i + 1], input[i + 2]); };
        const auto a = point(0), b = point(3), c = point(6), d = point(9);
        const auto u = b - a, v = d - c;
        std::array<double, 12> output{};
        const auto             store = [&](unsigned i, const Point& p) {
            output[i]     = p.x;
            output[i + 1] = p.y;
            output[i + 2] = p.z;
        };
#ifdef TS_REFERENCE_SMLIB
        double t, s;
        if (smgu_LinePlaneIntersect(a, u, c, v, t) == SM_SUCCESS) {
            output[0] = 1.;
            output[1] = t;
        }
        if (smgu_LineLineClosestPoint(a, u, c, v, t, s) == SM_SUCCESS) {
            output[2] = 1.;
            output[3] = t;
            output[4] = s;
        }
        Point hits[2];
        ULONG count;
        if (smgu_SegmentSegmentIntersect(a, b, c, d, input[12], count, hits) != SM_SUCCESS) {
            return 1;
        }
        output[5] = count;
        for (unsigned i = 0; i < count; ++i) {
            store(6 + 3 * i, hits[i]);
        }
#else
        if (const auto t = LinePlaneCrossing({a, u}, c, v)) {
            output[0] = 1.;
            output[1] = *t;
        }
        if (const auto pair = LineLineClosest({a, u}, {c, v})) {
            output[2] = 1.;
            output[3] = pair->x;
            output[4] = pair->y;
        }
        const auto hits = IntersectSegments({a, b}, {c, d}, input[12]).value();
        output[5]       = hits.count_;
        for (unsigned i = 0; i < hits.count_; ++i) {
            store(6 + 3 * i, hits.points_[i]);
        }
#endif
        std::cout.write(reinterpret_cast<const char*>(output.data()), sizeof(output));
    }
    return !std::cin.eof() || std::cin.gcount() || !std::cout.flush();
}
