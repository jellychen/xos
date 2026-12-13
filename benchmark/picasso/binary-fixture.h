/**
 * @file binary-fixture.h
 * @brief Deterministic multi-contour curves for clipped binary coverage checks.
 */
#ifndef XOS_PICASSO_BENCHMARK_BINARY_FIXTURE_H
#define XOS_PICASSO_BENCHMARK_BINARY_FIXTURE_H

#include "../../components/picasso/core/canvas.h"
#include "../../components/picasso/geometry/path.h"

#include <cstdint>

#include <array>
#include <random>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Integer translations that cut different sides of the viewport.
 */
inline constexpr std::array<Point, 3> kBinaryPlacements{
    Point{},
    Point{-11, 7},
    Point{13, -17}
};

/**
 * @brief Generate one case in the shared sequence of open and closed contours.
 * @param random Generator initially seeded with 982351 and advanced in trial order.
 * @param trial Zero-based case number.
 * @param quadratic Use quadratic segments in place of cubics.
 * @return Path in local coordinates.
 */
inline Path BinaryFixture(std::mt19937& random, int trial, bool quadratic = false) {
    /**
     * @brief Samples a 24.8 control point, including points outside each viewport edge.
     * @return Next deterministic point in drawing order.
     */
    const auto point = [&] {
        return Point{
            (static_cast<int>(random() % 32000) - 5400) / 256.0,
            (static_cast<int>(random() % 29000) - 5200) / 256.0};
    };
    Path path;
    for (int contour = 0; contour < 1 + trial % 3; ++contour) {
        path.MoveTo(point());
        for (int k = 0; k < 1 + (trial + contour) % 4; ++k) {
            const auto first = point(), second = point(), end = point();
            if (quadratic) {
                path.QuadraticTo(first, end);
            } else {
                path.CubicTo(first, second, end);
            }
        }
        if ((trial + contour) % 2) {
            path.Close();
        }
    }

    return path;
}

/**
 * @brief Verify independently generated Skia m144 masks without linking the reference library.
 * @param canvas A reusable 97 by 83 CPU or device target.
 * @return True when each winding rule and translation matches CheckBinaryViewports.
 */
inline bool VerifyBinaryMasks(Canvas& canvas) {
    constexpr std::array<std::array<std::uint64_t, 6>, 2> kExpected{
        {{0x2d385ffb0bffcec6,
          0x4ba001ea9fcadfc9,
          0x811d915964c14d0a,
          0xbd8cedaa6032dbc4,
          0x1e231a7fed193233,
          0x1a46d82669598b1b},
         {0x009ad4b5a28701a5,
          0x3c358c60c9c8e098,
          0xc7b2d18afe49fe80,
          0xcf3c49373d156028,
          0x58d6b73201eab651,
          0xb58f8df529310b69}}
    };
    Paint paint;
    paint.SetColor(0xffffffff);
    paint.SetAntialias(false);
    for (bool quadratic : {false, true}) {
        std::array<std::uint64_t, 6> digests;
        digests.fill(14695981039346656037ULL);
        std::mt19937 random(982351);
        for (int trial = 0; trial < 96; ++trial) {
            const auto path = BinaryFixture(random, trial, quadratic);
            for (std::size_t phase = 0; phase < digests.size(); ++phase) {
                paint.SetFillRule(phase < 3 ? FillRule::WINDING : FillRule::EVEN_ODD);
                canvas.Clear();
                canvas.Draw(path, kBinaryPlacements[phase % 3], paint);
                const auto& target = canvas.Target();
                for (int y = 0; y < 83; ++y) {
                    for (auto pixel : target.Row(y)) {
                        if (pixel && pixel != 0xffffffff) {
                            return false;
                        }
                        digests[phase] = (digests[phase] ^ (pixel != 0)) * 1099511628211ULL;
                    }
                }
            }
        }
        if (digests != kExpected[quadratic]) {
            return false;
        }
    }
    return true;
}

}

#endif
