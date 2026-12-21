/**
 * @file solid-point-set-compare.cc
 * @brief Compares fitting diagnostics and sampled stroke operations on binary fixtures.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

#ifdef TS_REFERENCE_SMLIB
#include <StdAfx.h>
#include <SmGeomUtility.h>
#else
#include <solid/datum/plane-fit.h>
#include <solid/datum/points.h>
#endif

namespace {

/**
 * @brief Reads the requested number of consecutive doubles.
 * @param data Writable double array.
 * @return True on a complete record.
 */
bool Read(auto& data) {
    return bool(std::cin.read(reinterpret_cast<char*>(data.data()), data.size() * sizeof(double)));
}

/**
 * @brief Emits ordered double values without vector padding.
 * @param data Contiguous array of doubles.
 */
void Write(const auto& data) {
    std::cout.write(reinterpret_cast<const char*>(data.data()), data.size() * sizeof(double));
}

}

/**
 * @brief Times the fit after loading the input and writes diagnostics in model units.
 * @return Nonzero on bad input, solver failure or a partial write.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    using Clock = std::chrono::steady_clock;
    std::chrono::nanoseconds total{};
    std::uint32_t            count;
    std::array<double, 12>   args;
    while (std::cin.read(reinterpret_cast<char*>(&count), sizeof(count))) {
        if (count > 1000000 || !Read(args)) {
            return 1;
        }
#ifdef TS_REFERENCE_SMLIB
        SmTArray<SmPoint3d> points;
#else
        using namespace XOS::TS::Solid;
        std::vector<glm::dvec3> points;
        points.reserve(count);
#endif
        for (std::uint32_t i = 0; i < count; ++i) {
            std::array<double, 3> p;
            if (!Read(p)) {
                return 2;
            }
#ifdef TS_REFERENCE_SMLIB
            points.Add(SmPoint3d(p[0], p[1], p[2]));
#else
            points.emplace_back(p[0], p[1], p[2]);
#endif
        }
#ifdef TS_REFERENCE_SMLIB
        SmPointSetType type;
        SmVector3d     center, normal;
        double         gap, radius;
        const auto     start = Clock::now();
        const auto     status =
            smgu_BestFitPlaneToPoints(points, args[0], type, center, normal, gap, radius);
        total += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (status != SM_SUCCESS) {
            return 3;
        }
        Write(std::array{
            double(type), center.x, center.y, center.z, normal.x, normal.y, normal.z, gap, radius});
#else
        const auto start = Clock::now();
        const auto fit   = FitPointSet(points, args[0]);
        total += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        if (!fit) {
            return 3;
        }
        const auto& [type, center, normal, gap, radius] = *fit;
        Write(std::array{
            double(type), center.x, center.y, center.z, normal.x, normal.y, normal.z, gap, radius});
        const auto pair = [&](int i) { return glm::dvec2(args[i], args[i + 1]); };
        const auto hit  = SegmentBandContact({pair(2), pair(4)}, {pair(6), pair(8)}, pair(10));
        const auto path = SimplifyPolyline(points, args[0], args[1]);
        Write(std::array{
            double(hit.has_value()), hit ? hit->x : 0., hit ? hit->y : 0., double(path.size())});
        for (const auto& p : path) {
            Write(std::array{p.x, p.y, p.z});
        }
#endif
    }
    std::cerr << total.count() << '\n';
    return std::cin.eof() && !std::cin.gcount() && std::cout ? 0 : 4;
}
