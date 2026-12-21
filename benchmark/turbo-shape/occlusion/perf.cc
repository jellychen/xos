/**
 * @file perf.cc
 * @brief Measures fresh and reused builds, mixed visibility and nearest hits on identical meshes.
 */

#include "terrain.h"
#include "../../../components/turbo-shape/base/parallel/parallel.h"
#include "../../../components/turbo-shape/occlusion/occlusion.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace {
using namespace XOS::TS;
using namespace XOS::TS::Test;

/**
 * @brief Number of independent targets in the short interactive batch.
 */
constexpr std::size_t kShort = 4096;

/**
 * @brief Number of targets in the large throughput batch.
 */
constexpr std::size_t kLong = 65536;

/**
 * @brief Measures complete synchronous calls, including dispatch and worker joins.
 * @tparam Samples Odd number of measured iterations.
 * @param run Operation with externally observable results.
 * @return Median elapsed time in milliseconds.
 * @throws std::exception Propagates a failed measurement or workload check.
 */
template <std::size_t Samples, typename Function>
[[nodiscard]] double Measure(const Function& run) {
    /*
     * Store the short timing series on the stack and sort outside the measured interval.
     */
    using Clock = std::chrono::steady_clock;
    std::array<double, Samples> samples;
    for (auto& elapsed : samples) {
        const auto start = Clock::now();
        run();
        elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }
    std::sort(samples.begin(), samples.end());
    return samples[Samples / 2];
}

/**
 * @brief Checks every target against the analytically separated sides of the terrain.
 * @param flags Measured output for one batch.
 * @throws std::runtime_error If a point has unexpected visibility.
 */
void Check(std::span<const std::uint8_t> flags) {
    for (std::size_t i = 0; i < flags.size(); ++i) {
        if (flags[i] != (i % 2 == 0)) {
            throw std::runtime_error("Unexpected terrain visibility");
        }
    }
}

/**
 * @brief Runs both execution policies with an identical face list and query pool.
 * @param terrain Source grid in row-major or shuffled order.
 * @param layout Human-readable input order.
 * @param points Packed target coordinates for all timed calls.
 * @param flags Reusable output bytes.
 * @throws std::exception For allocation failure or incorrect query results.
 */
void Benchmark(
    const Terrain&          terrain,
    const char*             layout,
    std::span<const float>  points,
    std::span<std::uint8_t> flags) {
    /*
     * Start with an empty object for each fresh build. Timings include validation,
     * optional sorting and all hierarchy writes. Input generation is already complete.
     */
    Occlusion  tree;
    const auto count = terrain.indices_.size() / 3;
    const auto build = [&](bool parallel, OcclusionOrder policy = OcclusionOrder::AUTO) {
        tree.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            count,
            parallel,
            policy);
    };
    const auto          fresh = Measure<1>([&] { build(true); });
    const OcclusionView view(glm::mat4(1), kEye);
    tree.Visibility(view, points, flags);
    Check(flags);
    const auto serial = Measure<3>([&] { build(false); });
    tree.Visibility(view, points, flags, false);
    Check(flags);
    const auto reuse = Measure<5>([&] { build(true); });
    tree.Visibility(view, points, flags);
    Check(flags);

    /*
     * Use distinct inputs, consuming results to prevent hoisting a repeated single ray.
     */
    const auto target = [&](std::size_t i) {
        return glm::vec3(points[3 * i], points[3 * i + 1], points[3 * i + 2]);
    };
    std::size_t visible = 0;
    const auto  single  = Measure<7>([&] {
        visible = 0;
        for (std::size_t i = 0; i < kShort; ++i) {
            visible += tree.IsVisible(view, target(i));
        }
    });
    if (visible != kShort / 2) {
        throw std::runtime_error("Unexpected visible count");
    }

    /*
     * Every picking ray crosses the surface. Include normal and position reconstruction.
     */
    double     distance = 0;
    const auto ray      = Measure<7>([&] {
        distance = 0;
        for (std::size_t i = 0; i < kShort; ++i) {
            OcclusionHit hit;
            if (!tree.Intersect(view, kEye, target(i) - kEye, hit)) {
                throw std::runtime_error("Terrain picking miss");
            }
            distance += hit.distance_;
        }
    });
    if (!(distance > 2 * kShort && distance < 4 * kShort)) {
        throw std::runtime_error("Invalid world distance");
    }

    /*
     * Report caller-visible latency for two sizes and retain full correctness checks.
     */
    const auto batch =
        Measure<9>([&] { tree.Visibility(view, points.first(3 * kShort), flags.first(kShort)); });
    Check(flags.first(kShort));
    const auto throughput = Measure<7>([&] { tree.Visibility(view, points, flags); });
    Check(flags);

    /*
     * Measure refitting separately. All bounds and payloads are recomputed even
     * with identical fixture coordinates, but the previous permutation is reused.
     */
    const auto order = tree.Order();
    const auto refit = Measure<5>([&] { build(true, OcclusionOrder::REFIT); });
    tree.Visibility(view, points, flags);
    Check(flags);

    /*
     * Retained topology only needs new positions. Check all resulting visibility
     * flags again to detect stale bounds or a changed source permutation.
     */
    const auto vertices = Measure<5>([&] {
        if (!tree.RefitVertices(terrain.vertices_.data(), terrain.vertices_.size() / 3)) {
            throw std::runtime_error("Expected shared terrain vertices");
        }
    });
    tree.Visibility(view, points, flags);
    Check(flags);
    std::printf(
        "%zu,%s,%s,%.3f,%.3f,%.3f,%.3f,%.1f,%.1f,%.3f,%.3f,%.2f,%.3f\n",
        count,
        layout,
        order == OcclusionOrder::INPUT ? "input" : "morton",
        fresh,
        reuse,
        serial,
        refit,
        single * 1e6 / kShort,
        ray * 1e6 / kShort,
        batch,
        throughput,
        tree.StorageBytes() / 1048576.0,
        vertices);
    std::fflush(stdout);
}

/**
 * @brief Separates reserve and release latency from the cost of touching all model data.
 * @param terrain Input-order grid with shared vertices.
 * @throws std::exception On insufficient reservation, failed growth or an incorrect ray hit.
 */
void MeasureStorage(const Terrain& terrain) {
    /*
     * Run the same API on each allocator version. Reserving a maximum triangle
     * count includes both allocation and destruction but no geometry or node writes.
     */
    const auto count   = terrain.indices_.size() / 3;
    const auto reserve = Measure<101>([&] {
        const Occlusion tree(count);
        if (tree.StorageBytes() < 40 * count) {
            throw std::runtime_error("Insufficient preallocated storage");
        }
    });
    const auto build   = [&](Occlusion& tree, std::size_t faces) {
        tree.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            faces,
            true,
            OcclusionOrder::INPUT);
    };
    const OcclusionView view(glm::mat4(1), kEye);
    const auto          verify = [&](const Occlusion& tree) {
        OcclusionHit hit;
        if (tree.TriangleCount() != count || !tree.Intersect(view, kEye, {0, 0, -1}, hit)) {
            throw std::runtime_error("Invalid result after storage change");
        }
    };

    /*
     * Use a half-size populated tree to force growth. Time only the full build.
     * Warm the worker pool before collecting the individual wall-clock samples.
     */
    {
        Occlusion warm;
        build(warm, count);
        verify(warm);
    }
    for (unsigned run = 1; run <= 7; ++run) {
        double fresh = 0;
        {
            Occlusion tree;
            fresh = Measure<1>([&] { build(tree, count); });
            verify(tree);
        }
        Occlusion tree;
        build(tree, count / 2);
        const auto smaller = tree.StorageBytes();
        const auto grow    = Measure<1>([&] { build(tree, count); });
        verify(tree);
        const auto bytes = tree.StorageBytes();
        const auto reuse = Measure<3>([&] { build(tree, count); });
        verify(tree);
        if (bytes <= smaller || tree.StorageBytes() != bytes) {
            throw std::runtime_error("Unexpected capacity during growth or reuse");
        }
        std::printf(
            "%zu,%u,%.3f,%.6f,%.6f,%.6f,%zu\n",
            count,
            run,
            reserve * 1000,
            fresh,
            grow,
            reuse,
            bytes);
    }
    std::fflush(stdout);
}

/**
 * @brief Compares submission with the total time until a verified first result.
 * @param terrain Identical local geometry reused by both construction modes.
 * @param layout Submitted face order recorded for this grid.
 * @param points Mixed queries with even targets visible and odd targets hidden.
 * @param flags Preallocated output with at least kShort slots.
 * @throws std::exception On unexpected readiness, results or buffer growth.
 */
void MeasureLazy(
    const Terrain&          terrain,
    const char*             layout,
    std::span<const float>  points,
    std::span<std::uint8_t> flags) {
    /*
     * Reuse both arrays across policies. Alternate their order each round so
     * neither policy always follows the more recent geometry writes.
     */
    using Clock = std::chrono::steady_clock;
    const OcclusionView view(glm::mat4(1), kEye);
    const auto          count = terrain.indices_.size() / 3;
    Occlusion           tree;
    const auto          submit = [&](bool parallel, OcclusionBuildMode mode) {
        tree.Build(
            terrain.vertices_.data(),
            terrain.vertices_.size() / 3,
            terrain.indices_.data(),
            count,
            parallel,
            OcclusionOrder::AUTO,
            mode);
    };
    submit(true, OcclusionBuildMode::EAGER);
    const auto      bytes = tree.StorageBytes();
    const glm::vec3 blocked(points[3], points[4], points[5]);
    const auto      batch = [&](bool parallel) {
        tree.Visibility(view, points.first(3 * kShort), flags.first(kShort), parallel);
    };
    for (bool parallel : {false, true}) {
        for (bool many : {false, true}) {
            for (unsigned round = 0; round < 5; ++round) {
                for (unsigned turn = 0; turn < 2; ++turn) {
                    const bool lazy  = (turn + round) % 2 != 0;
                    const auto mode  = lazy ? OcclusionBuildMode::LAZY : OcclusionBuildMode::EAGER;
                    const auto start = Clock::now();
                    submit(parallel, mode);
                    const auto submitted = Clock::now();
                    const bool pending   = tree.IsBuildPending();
                    if (many) {
                        batch(parallel);
                    } else {
                        flags[0] = tree.IsVisible(view, blocked);
                    }
                    const auto finished = Clock::now();
                    const auto built    = tree.BuiltNodeCount();
                    if (pending != lazy || tree.IsBuildPending() || tree.StorageBytes() != bytes ||
                        (!many && flags[0]) || !built ||
                        (lazy ? built >= tree.TotalNodeCount() : built != tree.TotalNodeCount())) {
                        throw std::runtime_error("Invalid lazy result or state");
                    }
                    if (many) {
                        Check(flags.first(kShort));
                    }

                    /*
                     * Warm every standalone path before measuring its repeat cost.
                     * Record the node count above before touching these additional rays.
                     */
                    const auto query = [&] {
                        if (many) {
                            batch(parallel);
                        } else {
                            for (std::size_t i = 0; i < 256; ++i) {
                                const auto* p = points.data() + 3 * i;
                                flags[i]      = tree.IsVisible(view, {p[0], p[1], p[2]});
                            }
                        }
                    };
                    query();
                    const auto before = tree.BuiltNodeCount();
                    const auto warm   = Measure<3>(query);
                    if (before != tree.BuiltNodeCount()) {
                        throw std::runtime_error("Repeated batch expanded more nodes");
                    }
                    Check(flags.first(many ? kShort : 256));
                    using Ms = std::chrono::duration<double, std::milli>;
                    std::printf(
                        "%zu,%s,%s,%zu,%u,%s,%.6f,%.6f,%.6f,%.6f,%zu,%zu\n",
                        count,
                        layout,
                        parallel ? "parallel" : "serial",
                        many ? kShort : 1,
                        round + 1,
                        lazy ? "lazy" : "eager",
                        Ms(submitted - start).count(),
                        Ms(finished - submitted).count(),
                        Ms(finished - start).count(),
                        many ? warm : warm / 256,
                        built,
                        tree.TotalNodeCount());
                }
            }
        }
    }
    std::fflush(stdout);
}

/**
 * @brief Times full automatic rebuilds after changing all submitted vertex heights.
 * @param terrain Reusable grid whose heights alternate between the two configurations.
 * @param layout Source face order recorded with each individual measurement.
 * @throws std::exception On invalid geometry, stale hit positions or unexpected growth.
 */
void MeasureChanges(Terrain& terrain, const char* layout) {
    /*
     * Start from a populated tree. The same arrays are reused throughout, while
     * every height changes by a positive or negative affine function of X.
     */
    Occlusion  tree;
    const auto count = terrain.indices_.size() / 3;
    const auto build = [&] {
        tree.Build(
            terrain.vertices_.data(), terrain.vertices_.size() / 3, terrain.indices_.data(), count);
    };
    build();
    const auto          bytes = tree.StorageBytes();
    const OcclusionView view;
    const auto          probe = [&] {
        OcclusionHit hit;
        if (!tree.Intersect(view, kEye, {0, 0, -1}, hit)) {
            throw std::runtime_error("Missing rebuild probe");
        }
        return hit.position_.z;
    };
    auto previous = probe();
    for (unsigned step = 0; step < 16; ++step) {
        const float sign = step % 2 == 0 ? 1.f : -1.f;
        for (std::size_t i = 0; i < terrain.vertices_.size(); i += 3) {
            terrain.vertices_[i + 2] += sign * (0.35f + 0.025f * terrain.vertices_[i]);
        }

        /*
         * A vertical probe intersects the same XY coordinates after the shear,
         * so the change in hit height is known even between grid vertices.
         */
        const auto elapsed  = Measure<1>(build);
        const auto height   = probe();
        const auto expected = previous + sign * (0.35 + 0.025 * kEye.x);
        if (std::abs(height - expected) > 1e-6 || tree.StorageBytes() != bytes) {
            throw std::runtime_error("Invalid deformed mesh rebuild");
        }
        std::printf(
            "%zu,%s,%u,%.3f,%.8f,%.8f\n", count, layout, step + 1, elapsed, height, expected);
        previous = height;
    }
}

}

/**
 * @brief Runs exact triangle counts from 200,000 through 10,000,000.
 * @param argc Argument count including an optional grid size and workload.
 * @param argv Program name, optional face count and optional --deform, --lazy or --arena mode.
 * @return Zero for completed validated timings, two for an unsupported count.
 * @throws std::exception If a fixture cannot be built or a result fails verification.
 */
int main(int argc, char** argv) {
    /*
     * Integer dimensions ensure each requested count is exact without a degenerate tail.
     */
    constexpr std::pair<unsigned, unsigned> kGrids[] = {
        { 500,  200},
        { 500,  500},
        {1000,  500},
        {1000, 1000},
        {2000, 1250},
        {2500, 2000}
    };
    const auto                selected = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 0;
    const bool                arena    = argc > 2 && std::string_view(argv[2]) == "--arena";
    const bool                lazy     = argc > 2 && std::string_view(argv[2]) == "--lazy";
    const bool                changes  = argc > 2 && std::string_view(argv[2]) == "--deform";
    const auto                points   = Targets(changes || arena ? 0 : kLong);
    std::vector<std::uint8_t> flags(points.size() / 3);
    std::printf("workers=%d\n", XOS::TS::Base::Concurrency());
    if (arena) {
        std::puts("triangles,run,reserve_release_us,fresh_ms,grow_ms,reuse_ms,storage_bytes");
    } else if (lazy) {
        std::puts(
            "triangles,layout,execution,points,run,mode,submit_ms,first_ms,total_ms,warm_ms,built_"
            "nodes,total_nodes");
    } else if (changes) {
        std::puts("triangles,layout,step,rebuild_ms,hit_z,expected_z");
    } else {
        std::puts(
            "triangles,layout,order,fresh_ms,rebuild_ms,serial_ms,refit_ms,point_ns,ray_ns,"
            "batch_4096_ms,batch_65536_ms,storage_MiB,vertex_refit_ms");
    }
    bool ran = false;
    for (const auto& [width, height] : kGrids) {
        if (selected && 2 * width * height != selected) {
            continue;
        }
        Terrain terrain(width, height);
        if (arena) {
            MeasureStorage(terrain);
        } else if (lazy) {
            MeasureLazy(terrain, "rows", points, flags);
            terrain.Shuffle();
            MeasureLazy(terrain, "shuffled", points, flags);
        } else if (changes) {
            MeasureChanges(terrain, "rows");
            terrain.Shuffle();
            MeasureChanges(terrain, "shuffled");
        } else {
            Benchmark(terrain, "rows", points, flags);
            terrain.Shuffle();
            Benchmark(terrain, "shuffled", points, flags);
        }
        ran = true;
    }
    return ran ? 0 : 2;
}
