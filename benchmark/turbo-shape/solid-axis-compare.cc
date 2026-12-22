/**
 * @file solid-axis-compare.cc
 * @brief Replays analytic support tests and all ordered extrusion roots.
 */

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmAxis2Placement.h>
#else
#include <solid/solid.h>
#endif

#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>

namespace {
using Point = std::array<double, 3>;

/**
 * @brief Reads a finite vector from the current fixture.
 * @return Coordinates in reference order.
 */
Point Read() {
    Point p{};
    for (auto& x : p) {
        std::cin >> x;
    }
    return p;
}

#ifdef TS_REFERENCE_SMLIB
/**
 * @brief Applies the same input normalisation before the native placement constructor.
 * @param p Placement origin.
 * @param n Direction of the axis.
 * @return Fully placed native reference.
 */
SmAxis2Placement Place(Point p, Point n) {
    const auto       length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    SmAxis2Placement result(SmVector3d(n[0] / length, n[1] / length, n[2] / length), 0.);
    result.Translate(SmVector3d(p[0], p[1], p[2]));
    return result;
}
#else
using namespace XOS::TS::Solid;

/**
 * @brief Converts the three serialized coordinates to a kernel vector.
 * @param p Reference coordinates.
 * @return World-space point.
 */
glm::dvec3 Vector(Point p) {
    return {p[0], p[1], p[2]};
}

/**
 * @brief Prints one ordered output with a count for empty rays and tangencies.
 * @param values Original unsorted list.
 */
void Emit(const std::vector<double>& values) {
    std::cout << ' ' << values.size();
    for (double t : values) {
        std::cout << ' ' << t;
    }
}
#endif
}

/**
 * @brief Runs each test independently of the linked reference process.
 * @return Zero after a complete input stream.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    unsigned kind, other;
    while (std::cin >> kind >> other) {
        const auto p = Read(), z = Read(), q = Read(), k = Read(), start = Read(), dir = Read();
        double     r, t, h, s, u, v, tol, reach;
        if (!(std::cin >> r >> t >> h >> s >> u >> v >> tol >> reach)) {
            return 1;
        }
#ifdef TS_REFERENCE_SMLIB
        std::cout << int(Place(p, z).AreCoaxial(Place(q, k), tol, reach));
#else
        const FaceSurface a{FaceSurfaceKind(kind), Vector(p), Vector(z), r, t, h},
            b{FaceSurfaceKind(other), Vector(q), Vector(k), s, u, v};
        const auto at   = Vector(start);
        const auto hits = MeetingLevelsOnAxis(a, {at, Vector(dir)});
        if (!hits) {
            return 2;
        }
        const std::array points{at, Vector(q)};
        const auto coaxial = AreCoaxial({a.origin_, a.axis_}, {b.origin_, b.axis_}, tol, reach);
        const FaceExact label{
            AxialForm{AxialKind::LINEAR, 1., 1., 1., a.origin_, {1., 0., 0.}, a.axis_},
            {}
        };
        if (TurnsAbout(label, {b.origin_, b.axis_}, tol, reach) != coaxial) {
            return 4;
        }
        std::cout << coaxial << ' '
                  << SameSurface(a, b, tol, glm::dvec3(-reach), glm::dvec3(reach));
        Emit(ExtendedLevels(a, {}, points));
        Emit(MeetingLevels(a, {}, points));
        Emit(*hits);
#endif
        std::cout << '\n';
    }
    return std::cin.eof() ? 0 : 3;
}
