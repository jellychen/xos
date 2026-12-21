/**
 * @file solid-cubic-compare.cc
 * @brief Emits whole-cubic tests and complete profile subdivisions for differential checks.
 */

#if defined(TS_REFERENCE_SMLIB)
#include <StdAfx.h>
#include <nurbs.h>
#include <SmBSplineCurve.h>
#include <SmGeomUtility.h>
#else
#include "solid/curve/cubic.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string_view>
#include <vector>

namespace {
using Row = std::array<double, 12>;

/**
 * @brief Appends a standing and all original control coordinates.
 * @param output Flat record stream.
 * @param code Chord, curve or refusal.
 * @param row Cartesian coordinates.
 */
void Append(std::vector<double>& output, unsigned code, const Row& row) {
    output.push_back(code);
    output.insert(output.end(), row.begin(), row.end());
}

#if defined(TS_REFERENCE_SMLIB)
/**
 * @brief Calls both NVIDIA primitives on a polynomial unit-domain spline.
 * @param context Reference kernel session.
 * @param row Cartesian coordinates.
 * @param bound Finite chord distance.
 * @return Reference verdict after applying the profile chord tolerance.
 */
unsigned Classify(SmContext& context, const Row& row, double& bound) {
    NL_CPOINT pt[4]{};
    SmPoint3d positions[4];
    for (unsigned i = 0; i < 4; ++i) {
        pt[i].x      = row[3 * i];
        pt[i].y      = row[3 * i + 1];
        pt[i].z      = row[3 * i + 2];
        pt[i].w      = NL_NOW;
        positions[i] = SmPoint3d(pt[i].x, pt[i].y, pt[i].z);
    }
    double first, second, t;
    smgu_SegmentPointDistance(positions[0], positions[3], positions[1], first, t);
    smgu_SegmentPointDistance(positions[0], positions[3], positions[2], second, t);
    bound = std::max(first, second);
    if (bound <= 1.e-5) {
        return 0;
    }
    NL_CPOLYGON                     polygon{3, pt};
    double                          knots[] = {0, 0, 0, 0, 1, 1, 1, 1};
    NL_KNOTVECTOR                   vector{7, knots};
    NL_CURVE                        data{&polygon, 3, &vector};
    std::unique_ptr<SmBSplineCurve> curve(new (context) SmBSplineCurve(&data, 3, TRUE));
    return curve->AssertValid() ? 1 : 2;
}

/**
 * @brief Independently traverses midpoint restrictions with reference validity tests.
 * @param context Reference kernel session.
 * @param row Current Cartesian polygon.
 * @param depth Subdivision depth.
 * @param output Flat record stream.
 * @return False if the complete profile must roll back.
 */
bool Traverse(SmContext& context, Row row, unsigned depth, std::vector<double>& output) {
    double     bound;
    const auto code = Classify(context, row, bound);
    if (!depth) {
        output = {bound, double(code), 0.};
    }
    if (code == 2) {
        if (depth >= 53) {
            return false;
        }
        Row left = row, right = row;
        for (int i = 1; i <= 3; ++i) {
            for (int j = 0; j < 3 * (4 - i); ++j) {
                row[j] = (row[j] + row[j + 3]) / 2.;
            }
            std::copy_n(row.begin(), 3, left.begin() + 3 * i);
            std::copy_n(row.begin() + 3 * (3 - i), 3, right.begin() + 3 * (3 - i));
        }
        return Traverse(context, left, depth + 1, output) &&
               Traverse(context, right, depth + 1, output);
    }
    if (!code && depth) {
        double last = 0.;
        for (unsigned i = 3; i <= 9; i += 3) {
            double along = 0.;
            for (unsigned j = 0; j < 3; ++j) {
                along += (row[i + j] - row[j]) * (row[9 + j] - row[j]);
            }
            if (along <= last) {
                return false;
            }
            last = along;
        }
        if (std::sqrt(last) <= 1.e-5) {
            return false;
        }
    }
    Append(output, code, row);
    return true;
}
#endif
}

/**
 * @brief Reads twelve doubles per polygon and writes one variable-length record.
 * @param argc Argument count.
 * @param argv Optional checked mode for the native build.
 * @return Nonzero for invalid arguments or failed I/O.
 */
int main(int argc, char** argv) {
#if defined(TS_REFERENCE_SMLIB)
    (void)argv;
    if (argc != 1) {
        return 2;
    }
    SmContext context;
#else
    using namespace XOS::TS::Solid;
    const bool checked = argc == 2 && std::string_view(argv[1]) == "--checked";
    if (argc != 1 && !checked) {
        return 2;
    }
#endif
    Row                 row;
    std::vector<double> output;
    while (std::fread(row.data(), sizeof(double), row.size(), stdin) == row.size()) {
#if defined(TS_REFERENCE_SMLIB)
        if (!Traverse(context, row, 0, output)) {
            output.resize(3);
            Append(output, 2, row);
        }
        output[2] = double((output.size() - 3) / 13);
#else
        SpatialCubic cubic;
        for (unsigned i = 0; i < 4; ++i) {
            cubic[i] = {row[3 * i], row[3 * i + 1], row[3 * i + 2]};
        }
        const auto pieces = checked ? CubicPiecesChecked(cubic) : CubicPieces(cubic);
        const auto code =
            checked ? (pieces.size() == 1 ? pieces.front().standing_ : CubicStanding::REFUSED)
                    : ClassifyCubic(cubic).value_or(CubicStanding::REFUSED);
        output = {CubicChordBound(cubic), double(code), double(pieces.size())};
        for (const auto& piece : pieces) {
            for (unsigned i = 0; i < 4; ++i) {
                for (unsigned j = 0; j < 3; ++j) {
                    row[i * 3 + j] = piece.points_[i][j];
                }
            }
            Append(output, unsigned(piece.standing_), row);
        }
#endif
        if (std::fwrite(output.data(), sizeof(double), output.size(), stdout) != output.size()) {
            return 1;
        }
    }
    return std::ferror(stdin) || std::fflush(stdout);
}
