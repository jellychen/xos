/**
 * @file solid-allocations.cc
 * @brief Counts ordinary C++ heap requests during fresh and repeated surface queries.
 */

#include <solid/solid.h>
#include <solid/query/surface-cell.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
#include <vector>

namespace {
/**
 * @brief Total calls to the ordinary C++ allocation functions in this test executable.
 */
std::atomic<std::size_t> requests{0};

/**
 * @brief Reads the process allocation counter between synchronous operations.
 * @return Number of new and new[] requests so far.
 */
std::size_t Requests() noexcept {
    return requests.load(std::memory_order_relaxed);
}
}

/**
 * @brief Counts an unaligned allocation request for the instrumented executable.
 * @param size Byte count, with zero mapped to one addressable byte.
 * @return Owned memory from the C allocator.
 * @throws std::bad_alloc If the request fails.
 */
void* operator new(std::size_t size) {
    requests.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size ? size : 1)) {
        return p;
    }
    throw std::bad_alloc();
}

/**
 * @brief Routes array allocations through the same counter.
 * @param size Number of requested bytes.
 * @return Owned array memory.
 * @throws std::bad_alloc When allocation fails.
 */
void* operator new[](std::size_t size) {
    return ::operator new(size);
}

/**
 * @brief Releases a counted object.
 * @param p Pointer returned by new.
 */
void operator delete(void* p) noexcept {
    std::free(p);
}

/**
 * @brief Releases counted array storage.
 * @param p Pointer returned by new[].
 */
void operator delete[](void* p) noexcept {
    std::free(p);
}

/**
 * @brief Releases a counted object with known size.
 * @param p Pointer returned by new.
 * @param size Original size.
 */
void operator delete(void* p, std::size_t size) noexcept {
    static_cast<void>(size);
    std::free(p);
}

/**
 * @brief Releases an array with known size.
 * @param p Pointer returned by new[].
 * @param size Original size.
 */
void operator delete[](void* p, std::size_t size) noexcept {
    static_cast<void>(size);
    std::free(p);
}

namespace {
/**
 * @brief Compares new output vectors against a warmed pair on the same 10,000 queries.
 * @return True for verified isolated hits, misses and intervals with no repeated allocation.
 */
bool LineAllocations() {
    using namespace XOS::TS::Solid;
    using Point                     = glm::dvec3;
    const auto                basis = Basis::Uniform(2).value();
    std::array<glm::dvec4, 9> poles;
    for (unsigned j = 0; j < 3; ++j) {
        for (unsigned i = 0; i < 3; ++i) {
            poles[j * 3 + i] = {i * 2., j * 1.5, i == 1 && j == 1 ? 4. : 2., 1.};
        }
    }
    const auto        surface = Surface::Nurbs(basis, basis, poles);
    LineIntersections buffer;
    const auto        run = [&](unsigned i, bool reuse) {
        const double   u         = (i + .5) / 10000.;
        const unsigned kind      = i % 4;
        const Point    origin    = kind == 0   ? Point{4. * u, 1.5, 0.}
                                          : kind == 1 ? Point{u, 0., 2.}
                                          : kind == 2 ? Point{-1. - u, 1.5, 0.}
                                                      : Point{u, 1.5, 2.375};
        const Point    direction = kind % 2 ? Point{1., 0., 0.} : Point{0., 0., 1.};
        const auto     check     = [&](const LineIntersections& result) {
            const auto& hits   = result.points_;
            const auto& ranges = result.intervals_;
            if (kind == 1) {
                return hits.empty() && ranges.size() == 1 &&
                       std::abs(ranges[0].first.parameter_) < 1.e-11 &&
                       std::abs(ranges[0].second.parameter_ - 1.) < 1.e-11;
            }
            if (!ranges.empty()) {
                return false;
            }
            if (kind == 0) {
                return hits.size() == 1 &&
                       std::abs(hits[0].parameter_ - 2. - 2. * u * (1. - u)) < 1.e-11;
            }
            if (kind == 2) {
                return hits.empty();
            }
            return hits.size() == 2 && std::abs(hits[0].parameter_ + u - 1.) < 1.e-11 &&
                   std::abs(hits[1].parameter_ + u - 3.) < 1.e-11;
        };
        if (reuse) {
            return IntersectSurfaceLine(surface, origin, direction, buffer) && check(buffer);
        }
        const auto result = IntersectSurfaceLine(surface, origin, direction);
        return result && check(*result);
    };
    for (unsigned i = 0; i < 4; ++i) {
        if (!run(i, true)) {
            return false;
        }
    }
    std::array<std::array<long long, 7>, 2> times{};
    std::array<std::size_t, 2>              calls{};
    for (unsigned pass = 0; pass < 7; ++pass) {
        for (unsigned turn = 0; turn < 2; ++turn) {
            const auto mode   = (turn + pass) % 2;
            const auto before = Requests();
            const auto start  = std::chrono::steady_clock::now();
            for (unsigned i = 0; i < 10000; ++i) {
                if (!run(i, mode != 0)) {
                    return false;
                }
            }
            const auto elapsed = std::chrono::steady_clock::now() - start;
            times[mode][pass] =
                std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
            const auto count = Requests() - before;
            if (pass && count != calls[mode]) {
                return false;
            }
            calls[mode] = count;
        }
    }
    for (auto& values : times) {
        std::sort(values.begin(), values.end());
    }
    std::cout << "lines=10000 fresh_calls=" << calls[0] << " reused_calls=" << calls[1]
              << " fresh_median_ns=" << times[0][3] << " reused_median_ns=" << times[1][3] << '\n';
    return !calls[1] && !IntersectSurfaceLine(surface, Point(0.), Point(0.), buffer) &&
           buffer.points_.empty() && buffer.intervals_.empty();
}
}

/**
 * @brief Counts the allocations needed for a complete, repeatedly subdivided Bezier block.
 * @return True if each pass produces the same number of leaves.
 */
bool CellAllocations() {
    using namespace XOS::TS::Solid;
    const auto              axis = Basis::Uniform(7).value();
    std::vector<glm::dvec4> net;
    for (int j = 0; j < 8; ++j) {
        for (int i = 0; i < 8; ++i) {
            net.emplace_back(i, j, ((i + 3 * j) % 5) - 2., 1.);
        }
    }
    const auto                       surface = Surface::Nurbs(axis, axis, net);
    std::vector<Detail::SurfaceCell> cells;
    if (!Detail::SurfaceCells(surface, cells)) {
        return false;
    }
    const auto                count = cells.size(), before = Requests();
    std::array<long long, 31> times;
    for (auto& ns : times) {
        const auto start = std::chrono::steady_clock::now();
        if (!Detail::SurfaceCells(surface, cells) || cells.size() != count) {
            return false;
        }
        ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
                 std::chrono::steady_clock::now() - start)
                 .count();
    }
    const auto calls = Requests() - before;
    std::sort(times.begin(), times.end());
    std::cout << "cells=" << count << " allocations=" << calls / times.size()
              << " median_ns=" << times[times.size() / 2] << "\n";
    return count > 1;
}

/**
 * @brief Counts heap calls with geometry, parameter arrays and projection starts already prepared.
 * @return Nonzero on a query failure or unexpected serial heap allocation.
 */
int main() {
    using namespace XOS::TS::Solid;
    const auto              u = Basis::Uniform(3, 11).value();
    std::vector<glm::dvec4> net;
    for (int j = 0; j < 11; ++j) {
        for (int i = 0; i < 11; ++i) {
            net.emplace_back(i, j, .1 * i * j, 1.);
        }
    }
    const auto             surface = Surface::Nurbs(u, u, net);
    const SurfaceProjector projector(surface);
    const auto             sphere = Sphere(4.);
    std::vector<double>    coordinates(256);
    for (unsigned i = 0; i < 256; ++i) {
        coordinates[i] = double(i) / 255.;
    }
    const auto before = Requests();
    for (double t : coordinates) {
        const auto jet = surface.Jet(t, .5);
        if (!jet || !projector.Project(jet->point_)) {
            return 2;
        }
    }
    const auto queries = Requests();
    auto       grid    = surface.SampleGrid(coordinates, coordinates);
    const auto first   = Requests();
    for (int k = 0; k < 16; ++k) {
        if (!surface.SampleGrid(coordinates, coordinates, grid)) {
            return 3;
        }
    }
    const auto reused = Requests();
    const auto mesh   = sphere.Triangulate(.01);
    const auto built  = Requests();
    std::cout << "jet_projection_256=" << queries - before << " fresh_grid=" << first - queries
              << " reused_grid_16=" << reused - first << " sphere=" << built - reused << "\n";
#ifdef TS_SERIAL
    if (queries != before || first - queries != 1 || reused != first) {
        return 4;
    }
#endif
    return mesh && grid.size() == 65536 && CellAllocations() && LineAllocations() ? 0 : 1;
}
