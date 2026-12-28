/**
 * @file geometry.cc
 * @brief Compare geometry queries against Warp independently of BVH visitation order.
 */

#include "geometry.h"
#include "comparison.h"

#include <parallix/core/bvh.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>

namespace XOS::Parallix {

namespace {

/**
 * @brief Check the exact binary32 result, including the sign of zero.
 * @param column Output field identifier.
 * @param lane Logical sample index.
 * @param actual Raw result returned by the device.
 * @param expected Independent reference result.
 * @throws std::runtime_error For an unexpected result.
 */
void CheckGeometry(std::string_view column, std::size_t lane, float actual, float expected) {
    Observe(column, actual);
    if (std::bit_cast<std::uint32_t>(actual) != std::bit_cast<std::uint32_t>(expected)) {
        throw std::runtime_error(
            std::string(column) + " at " + std::to_string(lane) + " got " + std::to_string(actual) +
            " expected " + std::to_string(expected));
    }
}

/**
 * @brief Record two independent traversals with a shared set of input rays.
 * @param pair Column pair in the Warp fixture.
 * @param names Optional name inventory.
 * @param device Optional device-built tree for the mesh probes.
 * @return One pair of primitive bit sets per lane.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel
Traversals(unsigned pair, std::set<std::string_view>* names, const DeviceBvh* device = nullptr) {
    return Kernel([&] {
        const auto call = [&](std::string_view name, std::initializer_list<Value> args) {
            if (names) {
                names->insert(name);
            }
            return Exercised::Apply(name, args);
        };
        const auto    table  = device ? device->Bind() : Table("tree");
        const auto    data   = Input("samples");
        const auto    first  = Buffer("first");
        const auto    second = Buffer("second");
        const auto    read   = [&](unsigned j) { return data[Tid() * UInt(9) + UInt(j)]; };
        const Vector3 p{read(0), read(1), read(2)};
        const Vector3 d{read(3), read(4), read(5)};
        const auto    radius = read(6);
        const auto    h      = Max(radius, 0.0f);
        const auto    limit  = read(7);

        /*
         * Reject a cursor that clobbers the output index when reporting exhaustion.
         * Add bit weights so duplicate visits also change the expected sum.
         */
        const auto collect = [&](Value query, std::string_view next, bool bounded = false) {
            const auto id       = Local(UInt(999));
            const auto previous = Local(UInt(999));
            const auto mask     = Local(UInt(0));
            While(
                [&] { return bounded ? call(next, {query, id, limit}) : call(next, {query, id}); },
                [&] {
                    mask.Set(mask.Get() + (UInt(1) << id.Get()));
                    previous.Set(id.Get());
                });
            return Select((id.Get() ^ previous.Get()) < UInt(1), Float(mask.Get()), Constant(-1));
        };
        if (pair == 0 || pair == 3) {
            const bool mesh = pair == 3;
            const auto box  = call(
                mesh ? "mesh_query_aabb" : "bvh_query_aabb",
                {table, p.x_ - h, p.y_ - h, p.z_ - h, p.x_ + h, p.y_ + h, p.z_ + h});
            const auto sphere = call(
                mesh ? "mesh_query_sphere" : "bvh_query_sphere", {table, p.x_, p.y_, p.z_, radius});
            first.Store(Tid(), collect(box, mesh ? "mesh_query_aabb_next" : "bvh_query_next"));
            second.Store(Tid(), collect(sphere, mesh ? "mesh_query_next" : "bvh_query_next"));
        } else if (pair == 1) {
            const auto ray = call("bvh_query_ray", {table, p.x_, p.y_, p.z_, d.x_, d.y_, d.z_});
            const auto sweep =
                call("bvh_query_capsule", {table, p.x_, p.y_, p.z_, d.x_, d.y_, d.z_, radius});
            first.Store(Tid(), collect(ray, "bvh_query_next", true));
            second.Store(Tid(), collect(sweep, "bvh_query_next", true));
        } else {
            const auto group    = ToUInt(read(8));
            const auto tree     = call("mesh_get_bvh", {table});
            const auto root     = call("bvh_get_group_root", {tree, group});
            const auto faceRoot = call("mesh_get_group_root", {table, group});
            const auto lo       = Constant(-20);
            const auto hi       = Constant(20);
            const auto box      = call("bvh_query_aabb", {tree, lo, lo, lo, hi, hi, hi, root});
            const auto ray =
                call("bvh_query_ray", {tree, p.x_, p.y_, p.z_, d.x_, d.y_, d.z_, faceRoot});
            first.Store(Tid(), collect(box, "bvh_query_next"));
            second.Store(Tid(), collect(ray, "bvh_query_next"));
        }
    });
}

/**
 * @brief Check sparse signed groups, indexed attributes and root preservation.
 * @param computer Selected adapter.
 * @param graph Grouped refit probe.
 * @throws std::runtime_error For lost group membership or wrong attributes.
 */
void CheckRefit(const Computer& computer, const Kernel& graph) {
    std::array<Point3, 4> points{
        {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {0, 0, 2}}
    };
    std::array<Point3, 4> velocities{
        {{0, 0, 1}, {0, 0, 2}, {0, 0, 3}, {0, 0, 4}}
    };
    const std::array<std::uint32_t, 12> ids{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3};
    const std::array<std::int32_t, 4>   groups{-7, 0, INT32_MAX, -7};
    Bvh                                 tree(points, ids, velocities, groups);
    std::array<float, 12>               mask{}, index{}, height{}, speed{};
    for (int step = 0; step < 2; ++step) {
        if (step) {
            for (auto& point : points) {
                point[2] += 4;
            }
            for (auto& velocity : velocities) {
                velocity[2] *= -2;
            }
            tree.RefitIndexed(points, velocities);
        }
        computer.Run(graph, {mask, index, height, speed}, {}, {tree.Words()});
        for (std::size_t i = 0; i < ids.size(); ++i) {
            CheckGeometry("group-refit", i, mask[i], step ? 0.0f : 9.0f);
            CheckGeometry("group-index", i, index[i], float(ids[i]));
            CheckGeometry("group-position", i, height[i], points[ids[i]][2]);
            CheckGeometry("group-velocity", i, speed[i], velocities[ids[i]][2]);
        }
    }
}

}  // namespace

/**
 * @brief Record the same geometry programs for execution and code validation.
 * @param names Optional set receiving all Warp names used during recording.
 * @return Programs in reference column order.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> GeometryProbes(std::set<std::string_view>* names) {
    std::vector<Kernel> result;
    for (unsigned i = 0; i < 4; ++i) {
        result.push_back(Traversals(i, names));
    }
    result.push_back(Kernel([&] {
        constexpr std::string_view kName = "intersect_tri_tri";
        if (names) {
            names->insert(kName);
        }
        const auto            x = Input("triangles");
        std::array<Value, 18> args{};
        for (unsigned j = 0; j < args.size(); ++j) {
            args[j] = x[Tid() * UInt(18) + UInt(j)];
        }
        Buffer("intersects").Store(Tid(), Float(Exercised::Apply(kName, args)));
    }));
    for (std::string_view name :
         {"mesh_query_point_sign_normal", "mesh_query_point_sign_winding_number"}) {
        if (names) {
            names->insert(name);
        }
        result.push_back(Kernel([&] {
            const auto    table = Table("mesh");
            const auto    x     = Input("points");
            const auto    i     = Tid() * UInt(3);
            const Vector3 p{x[i], x[i + UInt(1)], x[i + UInt(2)]};
            const auto    bound = Constant(4);
            const auto    hit =
                Exercised::ApplyComponents(name, std::array{table, p.x_, p.y_, p.z_, bound});
            const auto closest = MeshEvalPosition(table, hit[2], hit[3], hit[4]);
            Buffer("sign").Store(Tid(), Select(hit[0], hit[1], Constant(0)));
            Buffer("distance").Store(Tid(), Select(hit[0], Length(closest - p), bound));
        }));
    }
    result.push_back(Kernel([] {
        const auto table = Table("mesh");
        const auto root  = MeshGetGroupRoot(table, UInt(0xfffffff9u));
        const auto lo    = Constant(-1);
        const auto hi    = Constant(3);
        const auto query = BvhQueryAabb(table, {lo, lo, lo}, {hi, hi, hi}, root);
        const auto id    = Local(UInt(0));
        const auto mask  = Local(UInt(0));
        While(
            [&] { return BvhQueryNext(query, id); },
            [&] { mask.Set(mask.Get() + (UInt(1) << id.Get())); });
        If(BvhQueryNext(query, id), [&] { mask.Set(UInt(999)); });
        Buffer("mask").Store(Tid(), Float(mask.Get()));
        Buffer("index").Store(Tid(), Float(MeshGetIndex(table, Tid())));
        Buffer("height").Store(Tid(), MeshGetPoint(table, Tid()).z_);
        Buffer("speed").Store(Tid(), MeshGetVelocity(table, Tid()).z_);
    }));
    result.push_back(Kernel([] {
        const auto       table = Table("mesh");
        const auto       data  = Input("rays");
        const auto       read  = [&](unsigned j) { return data[Tid() * UInt(9) + UInt(j)]; };
        const auto       root  = MeshGetGroupRoot(table, ToUInt(read(8)));
        const std::array args{
            table, read(0), read(1), read(2), read(3), read(4), read(5), Constant(10), root};
        const auto hit   = Exercised::ApplyComponents("mesh_query_ray", args);
        const auto any   = Exercised::Apply("mesh_query_ray_anyhit", args);
        const auto count = Exercised::Apply(
            "mesh_query_ray_count_intersections",
            std::array{table, args[1], args[2], args[3], args[4], args[5], args[6], root});
        Buffer("closest").Store(Tid(), Select(hit[0], Float(hit[2] + UInt(1)), Constant(0)));
        Buffer("occluded").Store(Tid(), Select(any, Constant(1), Constant(0)));
        Buffer("intersections").Store(Tid(), Float(count));
    }));
    result.push_back(Kernel([] {
        const auto tree    = Table("tree");
        const auto root    = MeshGetGroupRoot(tree, Tid());
        const auto present = root < UInt(UINT32_MAX);
        Buffer("matched").Store(Tid(), Select(present, Constant(1), Constant(0)));
        Buffer("position").Store(Tid(), MeshGetPoint(tree, Tid()).z_);
        Buffer("velocity").Store(Tid(), MeshGetVelocity(tree, Tid()).z_);
    }));
    return result;
}

/**
 * @brief Check spatial queries against Warp and grouped refits against original IDs.
 * @param computer Selected adapter.
 * @throws std::runtime_error For any missing or unequal observation.
 */
void TestGeometryQueries(const Computer& computer) {
    std::ifstream reference("benchmark/parallix/geometry-reference.txt");
    unsigned      faces = 0, rays = 0, pairs = 0, samples = 0;
    if (!(reference >> faces >> rays >> pairs >> samples) || faces != 8 || rays != 12 ||
        pairs != 104 || samples != 12) {
        throw std::runtime_error("Invalid Warp geometry reference");
    }
    const auto read = [&](auto& row) {
        for (auto& item : row) {
            if (!(reference >> item)) {
                throw std::runtime_error("Incomplete Warp geometry reference");
            }
        }
    };
    std::vector<Triangle>     triangles(faces);
    std::vector<Bounds>       boxes(faces);
    std::vector<std::int32_t> groups(faces);
    for (unsigned i = 0; i < faces; ++i) {
        auto& triangle = triangles[i];
        for (auto& vertex : triangle) {
            read(vertex);
        }
        reference >> groups[i];
        for (unsigned j = 0; j < 3; ++j) {
            auto [lo, hi]  = std::minmax({triangle[0][j], triangle[1][j], triangle[2][j]});
            boxes[i][0][j] = lo;
            boxes[i][1][j] = hi;
        }
    }

    /*
     * Use distinct BVH and mesh layouts, then run the same mesh predicates on
     * the device-built hierarchy without reading its nodes back to the host.
     */
    const auto                         programs = GeometryProbes();
    const Bvh                          bounds(boxes, groups);
    const Bvh                          mesh(triangles, groups);
    const DeviceBvh                    device(triangles);
    std::vector<float>                 inputs, a(rays), b(rays);
    std::vector<std::array<float, 11>> sets(rays);
    for (auto& row : sets) {
        std::array<float, 9> ray{};
        read(ray);
        inputs.insert(inputs.end(), ray.begin(), ray.end());
        read(row);
    }
    constexpr unsigned kColumns[][2] = {
        {0, 1},
        {2, 3},
        {4, 7},
        {5, 6},
        {5, 6}
    };
    constexpr std::string_view kLabels[] = {
        "aabb", "sphere", "ray", "capsule", "group-box", "mesh-box", "mesh-sphere", "group-ray"};
    for (unsigned pair = 0; pair < 5; ++pair) {
        if (pair < 4) {
            computer.Run(
                programs[pair],
                {View(inputs), View(a), View(b)},
                {},
                {pair < 2 ? bounds.Words() : mesh.Words()});
        } else {
            const std::array views{View(inputs), View(a), View(b)};
            computer.Run(
                device, Traversals(3, nullptr, &device), Dispatch{rays, {}, {}, {}, {}, {}, views});
        }
        for (unsigned i = 0; i < rays; ++i) {
            const auto [left, right] = kColumns[pair];
            CheckGeometry(kLabels[left], i, a[i], sets[i][left]);
            CheckGeometry(kLabels[right], i, b[i], sets[i][right]);
        }
    }

    /*
     * Check exact triangle queries using a group root or the missing-group sentinel.
     */
    std::vector<float> counts(rays);
    computer.Run(programs[8], {View(inputs), View(a), View(b), View(counts)}, {}, {mesh.Words()});
    for (unsigned i = 0; i < rays; ++i) {
        CheckGeometry("group-closest", i, a[i], sets[i][8]);
        CheckGeometry("group-any", i, b[i], sets[i][9]);
        CheckGeometry("group-count", i, counts[i], sets[i][10]);
    }

    /*
     * A nonempty ungrouped tree belongs to group zero. A damaged directory
     * must not expose its keys as coordinates or make absent velocities visible.
     */
    const Bvh                  plain(triangles);
    const Bvh                  empty(std::span<const Triangle>{});
    std::vector<std::uint32_t> damaged(mesh.Words().begin(), mesh.Words().end());
    damaged[2 + 8 * (2 * faces - 1)] = UINT32_MAX;
    std::array<float, 3> match{}, position{}, velocity{};
    for (const auto table :
         {plain.Words(), empty.Words(), std::span<const std::uint32_t>(damaged)}) {
        computer.Run(programs[9], {match, position, velocity}, {}, {table});
        for (unsigned i = 0; i < 3; ++i) {
            const bool valid = table.data() == plain.Words().data();
            CheckGeometry("implicit-group", i, match[i], valid && i == 0 ? 1.0f : 0.0f);
            CheckGeometry("checked-position", i, position[i], valid ? triangles[0][i][2] : 0.0f);
            CheckGeometry("checked-velocity", i, velocity[i], 0);
        }
    }

    /*
     * Compare each argument order to its own oracle, including degenerate faces.
     */
    inputs.clear();
    a.resize(pairs);
    std::vector<std::array<float, 2>> expected(pairs);
    for (auto& hit : expected) {
        std::array<float, 18> row{};
        read(row);
        inputs.insert(inputs.end(), row.begin(), row.end());
        read(hit);
    }
    for (int pass = 0; pass < 2; ++pass) {
        computer.Run(programs[4], {View(inputs), View(a)});
        for (unsigned i = 0; i < pairs; ++i) {
            CheckGeometry("triangle-contact", i, a[i], expected[i][pass]);
            auto start = inputs.begin() + 18 * i;
            std::swap_ranges(start, start + 9, start + 9);
        }
    }

    /*
     * Reconstruct the distance from the returned original face and barycentrics.
     */
    const std::array<Point3, 4> vertices{
        {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {0, 0, 2}}
    };
    const Bvh tetra(vertices, std::array<std::uint32_t, 12>{0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3});
    inputs.clear();
    a.resize(samples);
    b.resize(samples);
    std::vector<std::array<float, 4>> signedPoints(samples);
    for (auto& row : signedPoints) {
        Point3 point{};
        read(point);
        inputs.insert(inputs.end(), point.begin(), point.end());
        read(row);
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
        computer.Run(programs[5 + mode], {View(inputs), View(a), View(b)}, {}, {tetra.Words()});
        for (unsigned i = 0; i < samples; ++i) {
            CheckGeometry(mode ? "winding" : "pseudonormal", i, a[i], signedPoints[i][mode]);
            CheckGeometry("signed-distance", i, b[i], signedPoints[i][2 + mode]);
        }
    }
    CheckRefit(computer, programs[7]);
}

}  // namespace XOS::Parallix
