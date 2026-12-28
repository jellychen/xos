/**
 * @file rail-seeds.cc
 * @brief Reconstructs the initial side-edge parameters of two orthogonal box fillets.
 * @details Independent box specialization of NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "rail-stock.h"

#include <cmath>
#include <iomanip>

namespace {
using namespace RailStock;

/**
 * @brief Reflects a control point when stitching reverses the support face.
 * @param uv Coordinates on the primitive plane before swapping U and V.
 * @return Mirrored coordinates using the two normalized axes of the placement.
 */
Pair Mirror(Pair uv) {
    /*
     * SmFace::SwapUV normalizes the mirror axis once. SmAxis2Placement::GetZAxis
     * unitizes its cross product again. Keeping those two lengths distinct reproduces
     * the small diagonal entries of the original reflection matrix.
     */
    const double x        = 1. / std::sqrt(2.);
    const double z        = x / std::sqrt(x * x + x * x);
    const double diagonal = x * x - z * z;
    const double off      = x * x + z * z;
    return {diagonal * uv[0] + off * uv[1], off * uv[0] + diagonal * uv[1]};
}

/**
 * @brief Evaluates the mirrored degree-one trim in the order used by sm_BasisEval and sm_CrvEval.
 * @param a First UV control point.
 * @param b Last UV control point.
 * @param length Length of the side edge.
 * @param t Parameter measured from the lower end of the side edge.
 * @return Initial point projected onto the first offset surface in this solve.
 */
Pair Evaluate(Pair a, Pair b, double length, double t) {
    const double left = t, right = length - t;
    const double w0 = right / (right + left), w1 = left / (right + left);
    return {w0 * a[0] + w1 * b[0], w0 * a[1] + w1 * b[1]};
}

/**
 * @brief Evaluates the side trim of one rail at the current box end.
 * @param size Box dimensions.
 * @param edge Selected generator and its transverse coordinates.
 * @param rail Local rail number in the original cylinder ordering.
 * @param varying Coordinate of the side edge to intersect.
 * @param fixed Axis normal to the support plane.
 * @param end Generator coordinate at the chosen end.
 * @param radius Radius of the edge owning this starting guess.
 */
void Emit(
    const Point& size,
    const Pick&  edge,
    unsigned     rail,
    unsigned     varying,
    unsigned     fixed,
    double       end,
    double       radius) {
    /*
     * The box starts with XY, YZ and XZ frames. StitchAndOrient swaps the trims
     * at the negative X, positive Y and negative Z faces. A mirrored trim becomes
     * a spline, while an unchanged trim retains its analytic line evaluation.
     */
    const bool swapped = Swapped(edge, fixed);
    const auto point   = [&](double along) {
        const Pair uv = varying < edge.axis_ ? Pair{along, end} : Pair{end, along};
        return swapped ? Mirror(uv) : uv;
    };
    const double length   = size[varying];
    const double fraction = radius / length;
    const double t        = length * (edge.midpoint_[varying] == 0. ? fraction : 1. - fraction);
    const auto   a = point(0.), b = point(length);
    const auto   uv = swapped ? Evaluate(a, b, length, t) : point(t / length * length);

    std::cout << "seed " << edge.radius_ << ' ' << rail << ' ' << length << ' ' << t;
    for (auto pair : {a, b, uv}) {
        std::cout << ' ' << pair[0] << ' ' << pair[1];
    }
    std::cout << '\n';
}

/**
 * @brief Orders the two supports and requests only the actual side-edge intersections.
 * @param size Cartesian box dimensions.
 * @param edge Generator being rounded.
 * @param other Other selected generator.
 * @param firstRadius First input radius shared by both guesses at the common corner.
 */
void Rails(const Point& size, const Pick& edge, const Pick& other, double firstRadius) {
    const auto [a, b] = Axes(edge);

    /*
     * At the common corner only one side remains for the edge intersection.
     * The second contact there is a rail-to-rail solve outside this test.
     */
    for (double end : {0., size[edge.axis_]}) {
        const bool   shared = end == other.midpoint_[edge.axis_];
        const double radius = shared ? firstRadius : edge.radius_;
        if (!shared || other.axis_ == b) {
            Emit(size, edge, 0, a, b, end, radius);
        }
        if (!shared || other.axis_ == a) {
            Emit(size, edge, 1, b, a, end, radius);
        }
    }
}
}

/**
 * @brief Consumes the existing two_distinct stock format and emits six initial guesses per box.
 * @return Zero on success or a nonzero status for malformed input.
 */
int main() {
    std::cout << std::setprecision(17);
    unsigned id;
    while (std::cin >> id) {
        unsigned kind, mode, offset, count;
        Point    size;
        Require(bool(std::cin >> kind >> size[0] >> size[1] >> size[2] >> mode >> offset >> count));
        Require(
            kind == 5 && mode == 1 && offset == 0 && count == 2 &&
            std::ranges::all_of(size, [](double x) { return x > 0. && std::isfinite(x); }));
        const auto a = Read(size), b = Read(size);
        Require(a.axis_ != b.axis_ && a.radius_ != b.radius_);
        const auto common = 3 - a.axis_ - b.axis_;
        Require(a.midpoint_[common] == b.midpoint_[common]);
        std::cout << "id " << id << '\n';
        Rails(size, a, b, a.radius_);
        Rails(size, b, a, a.radius_);
    }
    return std::cin.eof() ? 0 : 1;
}
