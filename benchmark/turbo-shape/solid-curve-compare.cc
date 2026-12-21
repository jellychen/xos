/**
 * @file solid-curve-compare.cc
 * @brief Replays weighted curve queries in separately linked native and SMLib programs.
 */

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <iomanip>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <nurbs.h>
#include <SmNurbsCrv.h>
#include <SmBSplineCurve.h>
#else
#include <solid/curve/curve.h>
#include <solid/curve/fit.h>
#include <solid/curve/uv-spline.h>
#endif

namespace {
#ifdef TS_REFERENCE_SMLIB
using Pole = NL_CPOINT;
#else
using namespace XOS::TS::Solid;
using Pole = glm::dvec4;
#endif
using Clock = std::chrono::steady_clock;

/**
 * @brief Writes one length-prefixed block of native doubles with no padding.
 * @param output Binary result file.
 * @param data Consecutive values, empty on rejection.
 */
void Block(std::ostream& output, std::span<const double> data = {}) {
    const auto size = std::uint32_t(data.size());
    output.write(reinterpret_cast<const char*>(&size), sizeof(size));
    if (size) {
        output.write(reinterpret_cast<const char*>(data.data()), size * sizeof(double));
    }
}

/**
 * @brief Records one complete knot vector and projective polygon.
 * @param output Comparison file.
 * @param knots Full knot sequence.
 * @param poles Weighted control points.
 */
void Net(std::ostream& output, std::span<const double> knots, std::span<const Pole> poles) {
    std::vector<double> data;
    data.reserve(1 + knots.size() + poles.size() * 4);
    data.push_back(double(knots.size()));
    data.insert(data.end(), knots.begin(), knots.end());
    for (const auto& h : poles) {
        data.insert(data.end(), {h.x, h.y, h.z, h.w});
    }
    Block(output, data);
}

/**
 * @brief Compares native domains, complete polygons and the two line constructors.
 * @param input Sequence of degree, size, full knots, homogeneous poles and two XYZ triples.
 * @param output Binary records of each primitive, including empty blocks for rejected curves.
 * @param mode Choose raw arrays, representable curves or modeling admission.
 * @return True for a complete stream with valid input splines.
 */
bool Orientation(std::istream& input, std::ostream& output, std::string_view mode) {
    const bool checked = mode == "orientation-checked";
#ifdef TS_REFERENCE_SMLIB
    if (checked) {
        return false;
    }
#endif
    std::array<std::uint32_t, 2> header;
    while (input.read(reinterpret_cast<char*>(header.data()), sizeof(header))) {
        const auto [degree, count] = header;
        if (!degree || degree > 16 || count <= degree || count > 4096) {
            return false;
        }
        std::vector<double> knots(count + degree + 1), weights(count);
        std::vector<Pole>   poles(count);
        input.read(reinterpret_cast<char*>(knots.data()), knots.size() * sizeof(double));
        for (unsigned i = 0; i < count; ++i) {
            std::array<double, 4> point;
            if (!input.read(reinterpret_cast<char*>(point.data()), sizeof(point))) {
                return false;
            }
            poles[i]   = {point[0], point[1], point[2], point[3]};
            weights[i] = point[3];
        }
        std::array<double, 6> line;
        if (!input.read(reinterpret_cast<char*>(line.data()), sizeof(line))) {
            return false;
        }
#ifdef TS_REFERENCE_SMLIB
        NL_KNOTVECTOR k{NL_INDEX(knots.size() - 1), knots.data()};
        NL_CPOLYGON   p{NL_INDEX(count - 1), poles.data()};
        NL_CURVE      source{&p, NL_DEGREE(degree), &k};
        NL_STACKS     memory{};
        N_InitNurbs(&memory);
        NL_CURVE        reversed{}, segment{}, ray{};
        const NL_POINT  a{line[0], line[1], line[2]}, b{line[3], line[4], line[5]};
        const NL_VECTOR v{line[3], line[4], line[5]};
        if (N_CrvReverse(&source, &reversed, &memory) || N_CrvReverse(&source, &source, &memory) ||
            N_CrvLineFrom2Pts(a, b, &segment, &memory) ||
            N_CrvLineFromPtAndVector(a, v, &ray, &memory)) {
            N_EndNurbs(&memory);
            return false;
        }
        Net(output, {reversed.knt->U, knots.size()}, {reversed.pol->Pw, count});
        Block(output, knots);
        for (unsigned i = 0; i < count; ++i) {
            weights[i] = poles[i].w;
        }
        Block(output, weights);
        for (const auto* result : {&segment, &ray}) {
            for (unsigned i = 0; i < 2; ++i) {
                auto& point = result->pol->Pw[i];
                if (point.w != NL_NOW) {
                    N_EndNurbs(&memory);
                    return false;
                }
                point.w = 1.;
            }
            Net(output, {result->knt->U, 4}, {result->pol->Pw, 2});
        }
        N_EndNurbs(&memory);
#else
        const auto basis  = Basis::Create(degree, knots);
        const auto source = basis ? Curve::Create(*basis, poles) : std::nullopt;
        if (!source) {
            return false;
        }
        if (mode == "orientation-raw") {
            const auto data = source->ReversedData();
            if (data.degree_ != degree) {
                return false;
            }
            Net(output, data.knots_, data.controls_);
        } else {
            try {
                const auto reversed =
                    checked ? source->ReversedChecked() : std::optional(source->Reversed());
                if (reversed) {
                    Net(output, reversed->Space().Knots(), reversed->Controls());
                } else {
                    Block(output);
                }
            } catch (const std::domain_error&) {
                Block(output);
            }
        }
        const auto metadata = ReversedMetadata(knots, weights);
        Block(output, metadata.first);
        Block(output, metadata.second);
        const glm::dvec3 a(line[0], line[1], line[2]), b(line[3], line[4], line[5]);
        const auto       write = [&](const std::optional<Curve>& result) {
            if (result) {
                Net(output, result->Space().Knots(), result->Controls());
            } else {
                Block(output);
            }
        };
        write(checked ? Curve::LineChecked(a, b) : Curve::Line(a, b));
        write(Curve::LineFromVector(a, b));
#endif
    }
    return input.eof() && !input.gcount() && output.flush();
}

/**
 * @brief Checks local basis rows, independent point and derivative paths and all knot edits.
 * @param input Clamped rational curve fixture.
 * @param output Ordered binary result blocks.
 * @param degree Degree of the current curve.
 * @param count Control point count.
 * @param repeats Number of derivative sweeps for timing.
 * @return True for a complete fixture.
 */
bool Replay(
    std::istream& input,
    std::ostream& output,
    unsigned      degree,
    unsigned      count,
    unsigned      repeats) {
    if (!degree || degree > 16 || count <= degree || count > 256) {
        return false;
    }
    std::vector<double> knots(count + degree + 1);
    std::vector<Pole>   poles(count);
    for (auto& u : knots) {
        input >> u;
    }
    for (auto& p : poles) {
        input >> p.x >> p.y >> p.z >> p.w;
    }
    std::array<double, 10> stations;
    for (auto& t : stations) {
        input >> t;
    }
    double insert, cut, lo, hi;
    if (!(input >> insert >> cut >> lo >> hi)) {
        return false;
    }
#ifdef TS_REFERENCE_SMLIB
    NL_KNOTVECTOR  k{NL_INDEX(knots.size() - 1), knots.data()};
    NL_CPOLYGON    p{NL_INDEX(count - 1), poles.data()};
    NL_CURVE       curve{&p, NL_DEGREE(degree), &k};
    SmBSplineCurve spline(&curve, 3, TRUE);
    auto           weighted = poles;
    for (auto& h : weighted) {
        h.z = NL_NOZ;
    }
    NL_CPOLYGON uvPolygon{p.n, weighted.data()};
    NL_CURVE    trim{&uvPolygon, curve.p, &k};
    auto        unweighted = poles;
    for (auto& h : unweighted) {
        h.z = NL_NOZ;
        h.w = NL_NOW;
    }
    NL_CPOLYGON poly{p.n, unweighted.data()};
    NL_CURVE    planar{&poly, curve.p, &k};
    const auto  jet = [&](double t, bool left, unsigned order, auto& values) {
        SmVector3d rows[5];
        if (spline.Evaluate(t, order, !left, rows, FALSE) != SM_SUCCESS) {
            return false;
        }
        for (unsigned i = 0; i <= order; ++i) {
            values[3 * i]     = rows[i].x;
            values[3 * i + 1] = rows[i].y;
            values[3 * i + 2] = rows[i].z;
        }
        return true;
    };
#else
    const auto basis = Basis::Create(degree, knots);
    if (!basis) {
        return false;
    }
    const auto              curve = Curve::Create(*basis, poles);
    std::vector<glm::dvec3> trim;
    std::vector<glm::dvec2> xyPoles;
    for (const auto& p : poles) {
        trim.emplace_back(p.x, p.y, p.w);
        xyPoles.emplace_back(p.x, p.y);
    }
    const auto uv     = UVSpline::Rational(knots, trim);
    const auto planar = UVSpline::Create(knots, xyPoles);
    if (!curve || !uv || !planar) {
        return false;
    }
    const auto jet = [&](double t, bool left, unsigned order, auto& values) {
        const auto rows = curve->Jet(t, order, left);
        if (!rows) {
            return false;
        }
        for (unsigned i = 0; i <= order; ++i) {
            for (int j = 0; j < 3; ++j) {
                values[3 * i + j] = (*rows)[i][j];
            }
        }
        return true;
    };
#endif
    std::array<double, 15> values{};
    if (repeats) {
        double     total = 0.;
        const auto start = Clock::now();
        for (unsigned i = 0; i < repeats; ++i) {
            for (double t : stations) {
                if (!jet(t, false, 2, values)) {
                    return false;
                }
                total += values[6] + values[4] + values[2];
            }
        }
        const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
        std::cout << std::setprecision(17) << degree << " " << elapsed << " " << total << "\n";
        return true;
    }
    for (double t : stations) {
#ifdef TS_REFERENCE_SMLIB
        SmPoint3d  pos;
        SmVector3d zero;
        if (spline.EvaluatePoint(t, pos) != SM_SUCCESS ||
            spline.Evaluate(t, 0, TRUE, &zero, FALSE) != SM_SUCCESS) {
            return false;
        }
        Block(output, std::array{pos.x, pos.y, pos.z});
        Block(output, std::array{zero.x, zero.y, zero.z});
#else
        const auto point = curve->Point(t);
        const auto zero  = curve->Jet(t, 0);
        if (!point || !zero) {
            return false;
        }
        Block(output, std::array{point->x, point->y, point->z});
        Block(output, std::array{zero->front().x, zero->front().y, zero->front().z});
        const auto limits = curve->Sides(t);
        if (!limits) {
            return false;
        }
#endif
        for (bool left : {false, true}) {
            std::array<double, 86> table{};
#ifdef TS_REFERENCE_SMLIB
            double* rows[GW_MAX_DEGREE]{};
            for (unsigned i = 0; i <= 4; ++i) {
                rows[i] = table.data() + 1 + i * (degree + 1);
            }
            NL_INDEX span;
            if (sm_BasisDerivs(&k, degree, t, left ? NL_RIGHT : NL_LEFT, 4, rows, &span)) {
                return false;
            }
            table[0] = span - degree;
#else
            const auto rows = basis->Evaluate(t, 4, left);
            if (!rows) {
                return false;
            }
            table[0] = double(rows->first_);
            for (unsigned i = 0; i <= 4; ++i) {
                std::copy_n(
                    rows->rows_[i].begin(), degree + 1, table.begin() + 1 + i * (degree + 1));
            }
#endif
            Block(output, std::span(table).first(1 + 5 * (degree + 1)));
            for (unsigned order = 1; order <= 4; ++order) {
                if (!jet(t, left, order, values)) {
                    return false;
                }
                Block(output, std::span(values).first(3 * (order + 1)));
            }
            std::array<double, 10> flat{};
#ifdef TS_REFERENCE_SMLIB
            NL_POINT rational[5]{};
            if (sm_CrvDerivs(&trim, t, left ? NL_RIGHT : NL_LEFT, 4, rational)) {
                return false;
            }
            for (unsigned i = 0; i <= 4; ++i) {
                flat[2 * i]     = rational[i].x;
                flat[2 * i + 1] = rational[i].y;
            }
            Block(output, flat);
            Block(output, std::span(values).subspan(3, 3));
            NL_POINT at{};
            if (t == knots.front() || t == knots.back()) {
                at.x = pos.x;
                at.y = pos.y;
            } else if (sm_CrvEval(&trim, t, left ? NL_RIGHT : NL_LEFT, &at)) {
                return false;
            }
            Block(output, std::array{at.x, at.y});
            Block(output, std::span(flat).first(4));
            NL_POINT polynomial[5]{};
            if (sm_CrvDerivs(&planar, t, left ? NL_RIGHT : NL_LEFT, 4, polynomial)) {
                return false;
            }
            for (unsigned i = 0; i <= 4; ++i) {
                flat[i * 2]     = polynomial[i].x;
                flat[i * 2 + 1] = polynomial[i].y;
            }
            Block(output, flat);
#else
            const auto xy = uv->Derivatives(t, 4, left);
            if (!xy) {
                return false;
            }
            for (unsigned i = 0; i <= 4; ++i) {
                flat[2 * i]     = (*xy)[i].x;
                flat[2 * i + 1] = (*xy)[i].y;
            }
            Block(output, flat);
            const auto side = left ? limits->first : limits->second;
            Block(output, std::array{side.x, side.y, side.z});
            const auto at         = uv->Point(t, left);
            const auto tangent    = uv->Jet(t, left);
            const auto polynomial = planar->Derivatives(t, 4, left);
            if (!at || !tangent || !polynomial) {
                return false;
            }
            Block(output, std::array{at->x, at->y});
            Block(
                output,
                std::array{
                    tangent->front().x, tangent->front().y, tangent->back().x, tangent->back().y});
            for (unsigned i = 0; i <= 4; ++i) {
                flat[i * 2]     = (*polynomial)[i].x;
                flat[i * 2 + 1] = (*polynomial)[i].y;
            }
            Block(output, flat);
#endif
        }
    }
#ifdef TS_REFERENCE_SMLIB
    NL_STACKS memory{};
    N_InitNurbs(&memory);
    NL_CURVE   added{}, a{}, b{}, piece{};
    const auto write = [&](const NL_CURVE& shape, bool ok) {
        if (ok) {
            Net(output,
                {shape.knt->U, std::size_t(shape.knt->m + 1)},
                {shape.pol->Pw, std::size_t(shape.pol->n + 1)});
        } else {
            Block(output);
        }
    };
    write(added, !N_CrvInsertKnot(&curve, insert, 1, &added, nullptr, &memory));
    const bool split = !N_CrvSplit(&curve, cut, &a, &b, &memory);
    write(a, split);
    write(b, split);
    write(piece, !N_CrvExtractCrvSeg(&curve, lo, hi, &piece, nullptr, &memory));
    N_EndNurbs(&memory);
#else
    const auto write = [&](const Curve* shape) {
        if (shape) {
            Net(output, shape->Space().Knots(), shape->Controls());
        } else {
            Block(output);
        }
    };
    const auto added = curve->Insert(insert);
    const auto split = curve->Split(cut);
    const auto piece = curve->Segment(lo, hi);
    write(added ? &*added : nullptr);
    write(split ? &split->first : nullptr);
    write(split ? &split->second : nullptr);
    write(piece ? &*piece : nullptr);
#endif
    return bool(output);
}
}

/**
 * @brief Loads a sequence of curve records with optional timing repetitions.
 * @param argc Argument count.
 * @param argv Fixture, comparison output and optional repetition count.
 * @return Zero after every curve completed.
 */
int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        return 1;
    }
    std::ifstream input(argv[1], std::ios::binary);
    std::ofstream output(argv[2], std::ios::binary);
    if (argc == 4 && (std::string_view(argv[3]) == "orientation" ||
                      std::string_view(argv[3]) == "orientation-raw" ||
                      std::string_view(argv[3]) == "orientation-checked")) {
        return Orientation(input, output, argv[3]) ? 0 : 2;
    }
    const unsigned repeats = argc == 4 ? std::stoul(argv[3]) : 0;
    unsigned       degree, count;
    while (input >> degree >> count) {
        if (!Replay(input, output, degree, count, repeats)) {
            return 2;
        }
    }
    return input.eof() && output ? 0 : 3;
}
