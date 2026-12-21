/**
 * @file solid-length-compare.cc
 * @brief Replays signed arc distances, lengths and curvature with separately linked kernels.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <fstream>
#include <iostream>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#else
#include <solid/curve/measure.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif

/**
 * @brief Computes the same scalar and geometric queries on both implementations.
 * @param input Text fixtures.
 * @param output Binary status and value records.
 * @param degree Polynomial degree.
 * @param count Number of homogeneous poles.
 * @param elapsed Cumulative nanoseconds excluding parsing and curve construction.
 * @return True for a complete input and output record.
 */
bool Replay(
    std::istream& input,
    std::ostream& output,
    unsigned      degree,
    unsigned      count,
    double&       elapsed) {
    if (!degree || degree > 16 || count <= degree || count > 256) {
        return false;
    }
    std::vector<double> knots(count + degree + 1);
    std::vector<Pole>   poles(count);
    for (auto& u : knots) {
        input >> u;
    }
    for (auto& h : poles) {
        input >> h.x >> h.y >> h.z >> h.w;
    }
    double a, b, eps, start, distance, t;
    bool   left;
    if (!(input >> a >> b >> eps >> start >> distance >> t >> left)) {
        return false;
    }
    std::array<double, 26> values{};
    using Clock = std::chrono::steady_clock;
#ifdef TS_REFERENCE_SMLIB
    NL_KNOTVECTOR  k{NL_INDEX(knots.size() - 1), knots.data()};
    NL_CPOLYGON    p{NL_INDEX(count - 1), poles.data()};
    NL_CURVE       curve{&p, NL_DEGREE(degree), &k};
    SmBSplineCurve spline(&curve, 3, TRUE);
    const auto     begin = Clock::now();
    SmBoolean      past  = FALSE;
    values[0]            = spline.Length(SmExtent1d(a, b), eps, values[1]) == SM_SUCCESS;
    values[2] = spline.FindParameterAtArcLength(start, distance, values[3], &past) == SM_SUCCESS;
    values[4] = past != FALSE;
    SmVector3d frame[3];
    if (spline.EvaluateGeometric(t, 2, !left, frame) == SM_SUCCESS &&
        frame[1].Unitize(FALSE) == SM_SUCCESS) {
        values[5] = 1.;
        for (unsigned i = 1; i < 3; ++i) {
            values[3 + 3 * i] = frame[i].x;
            values[4 + 3 * i] = frame[i].y;
            values[5 + 3 * i] = frame[i].z;
        }
    }
    double    mid;
    SmPoint3d center;
    double    total;
    if (spline.Length(SmExtent1d(a, b), eps, total) != SM_SUCCESS || total != values[1]) {
        return false;
    }
    if (total > 0. && spline.FindParameterAtArcLength(a, total * .5, mid, &past) == SM_SUCCESS &&
        spline.EvaluatePoint(std::clamp(mid, a, b), center) == SM_SUCCESS) {
        values[12] = 1.;
        values[13] = center.x;
        values[14] = center.y;
        values[15] = center.z;
    }
    const auto domain = spline.GetNaturalInterval();
    double     location;
    const bool reverse = std::signbit(distance);
    if (spline.FindParameterAtArcLength(
            reverse ? domain.GetMax() : domain.GetMin(), distance, location, &past) == SM_SUCCESS) {
        SmVector3d row[2];
        if (spline.Evaluate(location, 1, reverse, row, FALSE) != SM_SUCCESS) {
            return false;
        }
        values[16] = 1.;
        values[17] = location;
        values[18] = past != FALSE;
        values[19] = row[0].x;
        values[20] = row[0].y;
        values[21] = row[0].z;
        if (row[1].Unitize(FALSE) == SM_SUCCESS) {
            values[22] = 1.;
            values[23] = row[1].x;
            values[24] = row[1].y;
            values[25] = row[1].z;
        }
    }
#else
    const auto basis = Basis::Create(degree, knots);
    if (!basis) {
        return false;
    }
    const auto spline = Curve::Create(*basis, poles);
    if (!spline) {
        return false;
    }
    const auto       begin = Clock::now();
    const glm::dvec2 range{a, b};
    const auto       length = ArcLength(*spline, range, eps);
    values[0]               = length.has_value();
    values[1]               = length.value_or(0.);
    const auto result       = FindParameterAtArcLength(*spline, start, distance);
    if (result) {
        values[2] = 1.;
        values[3] = result->first;
        values[4] = result->second;
    }
    if (const auto frame = TangentAndCurvature(*spline, t, left)) {
        values[5] = 1.;
        for (int j = 0; j < 3; ++j) {
            values[6 + j] = frame->first[j];
            values[9 + j] = frame->second[j];
        }
    }
    if (const auto sample = LengthAndMidpoint(*spline, range, eps)) {
        if (sample->first != values[1]) {
            return false;
        }
        values[12] = 1.;
        values[13] = sample->second.x;
        values[14] = sample->second.y;
        values[15] = sample->second.z;
    }
    if (const auto sample = PointAtArcLength(*spline, std::abs(distance), std::signbit(distance))) {
        values[16] = 1.;
        values[17] = sample->parameter_;
        values[18] = sample->past_end_;
        values[19] = sample->point_.x;
        values[20] = sample->point_.y;
        values[21] = sample->point_.z;
        if (sample->tangent_) {
            values[22] = 1.;
            values[23] = sample->tangent_->x;
            values[24] = sample->tangent_->y;
            values[25] = sample->tangent_->z;
        }
    }
#endif
    elapsed += std::chrono::duration<double, std::nano>(Clock::now() - begin).count();
    if (!values[2]) {
        values[3] = values[4] = 0.;
    }
    output.write(reinterpret_cast<const char*>(values.data()), sizeof(values));
    return bool(output);
}
}

/**
 * @brief Runs a complete set of measurement queries.
 * @param argc Argument count.
 * @param argv Text input and binary output paths.
 * @return Zero after writing all records.
 */
int main(int argc, char** argv) {
    if (argc != 3) {
        return 2;
    }
    std::ifstream input(argv[1]);
    std::ofstream output(argv[2], std::ios::binary);
    if (!input || !output) {
        return 2;
    }
    unsigned degree, count;
    double   elapsed = 0.;
    while (input >> degree >> count) {
        if (!Replay(input, output, degree, count, elapsed)) {
            return 1;
        }
    }
    std::cout << std::fixed << elapsed << '\n';
    return input.eof() && output.flush() ? 0 : 1;
}
