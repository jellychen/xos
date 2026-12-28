/**
 * @file tiled-queries.cc
 * @brief Verify tiled spatial queries independently of lane and traversal order.
 */

#include "tiled-queries.h"
#include "comparison.h"

#include <parallix/core/bvh.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/mesh-view.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Two blocks own disjoint counters for more primitives than fit in one result tile.
 * The last three threads must visit every match even without a complete block.
 */
constexpr std::uint32_t kPrimitives = 133;
constexpr std::uint32_t kThreads    = kGroupSize + 3;

/**
 * @brief Record the canonical and deprecated spellings of one traversal.
 * @param begin Query constructor from the Warp inventory.
 * @param next Matching iterator advance.
 * @param ray Use a forward unbounded ray instead of box overlap.
 * @param names Optional output set of actual operations.
 * @return Per-primitive counters plus one completion record per active lane.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel Traversal(
    std::string_view            begin,
    std::string_view            next,
    bool                        ray,
    std::set<std::string_view>* names) {
    return Kernel([&] {
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            if (names) {
                names->insert(name);
            }
            return Exercised::Apply(name, args);
        };

        /*
         * Group zero examines bounds around x=0 and the tail examines x=8.
         * Each box touches a corner of the face bounds outside the triangle.
         */
        const auto tree    = Table("tree");
        const auto visits  = AtomicBuffer("visits", 2 * kPrimitives);
        const auto rounds  = Buffer("rounds");
        const auto block   = Tid() / UInt(kGroupSize);
        const auto x       = Float(block) * 8.0f;
        const auto zero    = Constant(0);
        const auto query   = ray ? call(begin, {tree, x, zero, zero, zero, zero, Constant(2)})
                                 : call(
                                       begin,
                                       {tree,
                                        x + 0.5f,
                                        Constant(0.5f),
                                        Constant(-200),
                                        x + 0.75f,
                                        Constant(0.75f),
                                        Constant(200)});
        const auto valid   = [&] { return call("tile_query_valid", {query}); };
        const auto advance = [&] { return call("untile", {call(next, {query})}); };

        /*
         * A query starts valid even for an empty tree. Validity remains true
         * through the last nonempty batch. Cap the loop to catch stale states.
         */
        const auto error = Local(Select(valid(), UInt(0), UInt(1)));
        const auto steps = Local(UInt(0));
        While(
            [&] { return steps.Get() < Select(valid(), UInt(kPrimitives + 2), UInt(0)); },
            [&] {
                const auto id     = advance();
                const auto active = valid();
                steps.Set(steps.Get() + UInt(1));
                If(id < UInt(UINT32_MAX), [&] {
                    error.Set(Select(active, error.Get(), UInt(1)));
                    If(UInt(kPrimitives) <= id, [&] { error.Set(UInt(1)); });
                    (void)AtomicAdd(visits, block * UInt(kPrimitives) + id, UInt(1));
                });
            });
        If(valid(), [&] { error.Set(UInt(1)); });
        const auto repeated = advance();
        If(repeated < UInt(UINT32_MAX), [&] { error.Set(UInt(1)); });
        If(valid(), [&] { error.Set(UInt(1)); });
        rounds.Store(Tid(), Select(error.Get() < UInt(1), Float(steps.Get()), Constant(-1)));
    });
}

/**
 * @brief Compare hit sets to analytic box tests and verify uniform termination.
 * @param computer Selected adapter.
 * @param graph Recorded traversal.
 * @param tree Populated or empty tree.
 * @param ray Exclude boxes behind the origin.
 * @param empty Launch a single active lane against empty storage.
 * @throws std::runtime_error If any query skips, repeats or invents a match.
 */
void CheckTraversal(
    const Computer& computer,
    const Kernel&   graph,
    const Bvh&      tree,
    bool            ray,
    bool            empty) {
    std::array<std::uint32_t, 2 * kPrimitives> hits{};
    std::vector<float>                         rounds(empty ? 1u : kThreads);
    computer.Run(graph, {rounds}, {}, {tree.Words()}, {hits});
    for (std::uint32_t block = 0; block < 2; ++block) {
        /*
         * One box in five belongs to the tail. Every eleventh box is behind
         * the ray, but both positive and negative z are inside the test box.
         */
        std::uint32_t matches = 0;
        for (std::uint32_t i = 0; i < kPrimitives; ++i) {
            const bool inBlock  = (i % 5 == 1) == (block == 1);
            const auto expected = !empty && inBlock && (!ray || i % 11 != 0) ? 1u : 0u;
            const auto actual   = hits[block * kPrimitives + i];
            ObserveWord("tiled.visits", actual);
            if (actual != expected) {
                throw std::runtime_error(
                    "Tiled query hit count at group " + std::to_string(block) + " primitive " +
                    std::to_string(i));
            }
            matches += expected;
        }
        const auto first = block * kGroupSize;
        if (first >= rounds.size()) {
            continue;
        }
        const auto width = std::min(kGroupSize, static_cast<std::uint32_t>(rounds.size()) - first);
        const auto least = (matches + width - 1) / width + 1;
        for (std::uint32_t lane = 0; lane < width; ++lane) {
            const auto value = rounds[first + lane];
            Observe("tiled.rounds", value);
            if (value != rounds[first] || value < float(least) || float(matches + 1) < value) {
                throw std::runtime_error(
                    "Invalid tiled query completion at lane " + std::to_string(first + lane));
            }
        }
    }
}

/**
 * @brief Look up original vertex attributes and original face corner IDs.
 * @param names Optional record of invoked Warp names.
 * @param tree Optional device builder. A null pointer selects a host snapshot.
 * @return Six fields for each of seven original or out-of-range indices.
 * @throws std::logic_error For invalid graph operations or mesh layout.
 */
Kernel ReadMesh(std::set<std::string_view>* names, const DeviceBvh* tree = nullptr) {
    return Kernel([&] {
        constexpr std::string_view kName = "mesh_get";
        if (names) {
            names->insert(kName);
        }
        const auto table = tree ? tree->Bind() : Table("mesh");
        const auto parts = Exercised::ApplyComponents(kName, std::array{table});
        if (parts.size() != 3) {
            throw std::logic_error("Expected mesh storage and two extents");
        }
        const MeshView   mesh{parts[0], parts[1], parts[2]};
        const auto       i = Tid() / UInt(6), field = Tid() % UInt(6);
        const auto       id = mesh.Index(i);
        const std::array values{
            Float(parts[1]),
            Float(parts[2]),
            Select(id < UInt(UINT32_MAX), Float(id), Constant(-1)),
            mesh.Point(i).z_,
            mesh.Velocity(i).x_,
            mesh.Point(id).z_};
        auto value = values[0];
        for (unsigned j = 1; j < values.size(); ++j) {
            value = Select(field < UInt(j), value, values[j]);
        }
        Buffer("attributes").Store(Tid(), value);
    });
}

/**
 * @brief Check unreferenced vertices and updates through both mesh construction paths.
 * @param computer Selected adapter.
 * @param graph Mesh table reader.
 * @throws std::runtime_error For incorrect counts, indices, positions or velocities.
 */
void CheckMesh(const Computer& computer, const Kernel& graph) {
    /*
     * Vertex four occurs in neither face. Change it independently of the
     * shared vertex so a face-expanded attribute array cannot pass this test.
     */
    std::array<Point3, 5> points{
        {{0, 0, 2}, {1, 0, 3}, {0, 1, 4}, {1, 1, 5}, {8, 6, 7}}
    };
    std::array<Point3, 5> speeds{
        {{1, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 0, 0}, {5, 0, 0}}
    };
    const std::array<std::uint32_t, 6> ids{2, 0, 1, 1, 3, 2};
    std::array<float, 15>              positions{}, velocities{};
    Bvh                                host(points, ids, speeds);
    const DeviceBvh       device(View(positions, {5, 3}), ids, View(velocities, {5, 3}));
    const auto            fused = ReadMesh(nullptr, &device);
    std::array<float, 42> fields{};
    const auto            check = [&](std::span<const Point3>        vertices,
                                      std::span<const std::uint32_t> corners,
                                      std::span<const Point3>        motion) {
        for (unsigned i = 0; i < 7; ++i) {
            const std::array expected{
                float(corners.size() / 3),
                float(vertices.size()),
                i < corners.size() ? float(corners[i]) : -1.0f,
                i < vertices.size() ? vertices[i][2] : 0.0f,
                i < motion.size() ? motion[i][0] : 0.0f,
                i < corners.size() ? vertices[corners[i]][2] : 0.0f};
            for (unsigned j = 0; j < expected.size(); ++j) {
                const auto actual = fields[6 * i + j];
                Observe("mesh.view", actual);
                if (actual != expected[j]) {
                    throw std::runtime_error(
                        "Mesh view mismatch at field " + std::to_string(6 * i + j));
                }
            }
        }
    };
    for (unsigned step = 0; step < 2; ++step) {
        if (step) {
            points[1][2] = 9;
            points[4][2] = 17;
            speeds[4][0] = -2;
            host.RefitIndexed(points, speeds);
        }
        for (unsigned i = 0; i < points.size(); ++i) {
            std::ranges::copy(points[i], positions.begin() + 3 * i);
            std::ranges::copy(speeds[i], velocities.begin() + 3 * i);
        }
        for (bool built : {false, true}) {
            fields.fill(-99);
            if (built) {
                computer.Run(device, fused, fields);
            } else {
                computer.Run(graph, {fields}, {}, {host.Words()});
            }
            check(points, ids, speeds);
        }
    }

    /*
     * With no faces every vertex is unreferenced. Check both packing paths
     * without hiding the absence of a hierarchy behind a nonempty triangle.
     */
    const std::span<const std::uint32_t> noFaces;
    Bvh                                  isolated(points, noFaces, speeds);
    const DeviceBvh builtPoints(View(positions, {5, 3}), noFaces, View(velocities, {5, 3}));
    fields.fill(-99);
    computer.Run(graph, {fields}, {}, {isolated.Words()});
    check(points, noFaces, speeds);
    fields.fill(-99);
    computer.Run(builtPoints, ReadMesh(nullptr, &builtPoints), fields);
    check(points, noFaces, speeds);

    /*
     * The point count word distinguishes an empty indexed mesh from
     * a box hierarchy even though neither one has any nodes.
     */
    const DeviceBvh empty(View({}, {0, 3}), noFaces);
    auto            snapshot = computer.BuildBvh(empty);
    const Bvh       emptyHost(std::span<const Point3>{}, noFaces);
    snapshot.RefitIndexed({});
    if (!empty.Stages().empty() || !std::ranges::equal(snapshot.Words(), emptyHost.Words())) {
        throw std::runtime_error("Inconsistent empty indexed mesh layout");
    }
    for (auto* scene : {&snapshot, &isolated}) {
        try {
            scene->Refit(std::span<const Bounds>{});
            throw std::runtime_error("Indexed mesh accepted a bounds refit");
        } catch (const std::invalid_argument&) {
            continue;
        }
    }
    fields.fill(-99);
    computer.Run(empty, ReadMesh(nullptr, &empty), fields);
    check({}, noFaces, {});

    /*
     * A triangle soup has sequential corner IDs and no velocity array.
     */
    const std::array<Triangle, 1>      triangles{{{points[2], points[4], points[0]}}};
    const std::array<std::uint32_t, 3> sequential{0, 1, 2};
    const Bvh                          soup(triangles);
    fields.fill(-99);
    computer.Run(graph, {fields}, {}, {soup.Words()});
    check(triangles[0], sequential, {});
}

}  // namespace

/**
 * @brief Record the cooperative queries and mesh accessor tested on each adapter.
 * @param names Optional inventory of Warp spellings used by these kernels.
 * @return Six traversal kernels followed by the mesh view kernel.
 * @throws std::logic_error For malformed graph operations.
 */
std::vector<Kernel> TiledQueryProbes(std::set<std::string_view>* names) {
    return {
        Traversal("tile_bvh_query_aabb", "tile_bvh_query_next", false, names),
        Traversal("tile_bvh_query_ray", "tile_bvh_query_next", true, names),
        Traversal("tile_mesh_query_aabb", "tile_mesh_query_aabb_next", false, names),
        Traversal("bvh_query_aabb_tiled", "bvh_query_next_tiled", false, names),
        Traversal("bvh_query_ray_tiled", "bvh_query_next_tiled", true, names),
        Traversal("mesh_query_aabb_tiled", "mesh_query_aabb_next_tiled", false, names),
        ReadMesh(names)};
}

/**
 * @brief Check primitive multiplicities, traversal completion and vertex attributes.
 * @param computer Selected adapter.
 * @throws std::runtime_error For mismatched results.
 */
void TestTiledQueries(const Computer& computer) {
    std::array<Bounds, kPrimitives>   boxes{};
    std::array<Triangle, kPrimitives> triangles{};
    for (std::uint32_t i = 0; i < kPrimitives; ++i) {
        const float x = i % 5 == 1 ? 8.0f : 0.0f;
        const float z = float(i + 1) * (i % 11 == 0 ? -1.0f : 1.0f);
        boxes[i]      = {
            {{x - 1, -1, z}, {x + 1, 1, z}}
        };
        triangles[i] = {
            {{x - 1, -1, z}, {x + 1, -1, z}, {x - 1, 1, z}}
        };
    }
    const Bvh  bounds(boxes), mesh(triangles);
    const Bvh  emptyBounds(std::span<const Bounds>{}), emptyMesh(std::span<const Triangle>{});
    const auto probes = TiledQueryProbes();
    for (unsigned i = 0; i < 6; ++i) {
        const bool faces = i % 3 == 2;
        const bool ray   = i % 3 == 1;
        CheckTraversal(computer, probes[i], faces ? mesh : bounds, ray, false);
        CheckTraversal(computer, probes[i], faces ? emptyMesh : emptyBounds, ray, true);
    }
    CheckMesh(computer, probes.back());
}

}  // namespace XOS::Parallix
