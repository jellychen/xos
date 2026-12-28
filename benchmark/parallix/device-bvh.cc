/**
 * @file device-bvh.cc
 * @brief Check device construction, fused traversal and borrowed buffers.
 */

#include "device-bvh.h"
#include "comparison.h"

#include <parallix/core/computer.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/task-graph.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {

namespace {
/**
 * @brief Check a mutable subrange and a runtime list of bindings.
 * @param computer Backend under test.
 * @throws std::runtime_error For incorrect array results.
 */
void TestSpans(const Computer& computer) {
    const auto         add = Kernel([] {
        const auto x = Buffer("x");
        x.Store(Tid(), x[Tid()] + Param("step"));
    });
    std::vector<float> values{-1, 1, 2, 3, -1};
    auto               sub = std::span(values).subspan(1, 3);
    const std::array   args{2.0f};
    computer.Run(add, sub, {2.0f});
    computer.Run(TaskGraph{add}, sub, std::span(args));
    const auto                    copy = Kernel([] {
        const auto x = Input("x");
        const auto y = Buffer("y");
        y.Store(Tid(), x[Tid()] + Param("step"));
    });
    std::array<float, 3>          out{};
    std::vector<std::span<float>> arrays{sub, out};
    computer.Run(copy, arrays, args);
    if (out != std::array<float, 3>{7, 8, 9}) {
        throw std::runtime_error("Span list");
    }
    computer.Run(TaskGraph{copy}, std::span(arrays), std::array{3.0f});
    if (values != std::vector<float>{-1, 5, 6, 7, -1} || out != std::array<float, 3>{8, 9, 10}) {
        throw std::runtime_error("Span subrange");
    }
}

/**
 * @brief Compare unsigned Warp operations against native arithmetic.
 * @param computer Backend under test.
 * @throws std::runtime_error For incorrect bit operations.
 */
void TestBits(const Computer& computer) {
    constexpr std::uint32_t x      = 0xd56789abu;
    const auto              kernel = Kernel([] {
        const auto    out = Buffer("bits");
        const auto    a = UInt(x), b = UInt(7);
        auto          value = UInt(0);
        std::uint32_t i     = 0;
        for (auto name :
             {"bit_and", "bit_or", "bit_xor", "invert", "lshift", "rshift", "mod", "bit_count"}) {
            const auto result =
                std::string_view(name) == "invert" || std::string_view(name) == "bit_count"
                    ? Exercised::Apply(name, std::array{a})
                    : Exercised::Apply(name, std::array{a, b});
            value = Select(Tid() < UInt(i++), value, LowWord(result));
        }
        out.Store(Tid(), Float(value & UInt(65535)));
    });
    std::vector<float>      out(8);
    computer.Run(kernel, out);
    const std::array<std::uint32_t, 8> expected{
        x & 7, x | 7, x ^ 7, ~x, x << 7, x >> 7, x % 7, std::popcount(x)};
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out[i] != float(expected[i] & 65535)) {
            throw std::runtime_error("Warp bit operations");
        }
    }
}
}

/**
 * @brief Read all indexed corner attributes and intersect the first face.
 * @param tree Optional device plan. Otherwise use a host word table.
 * @return One output array for six corner records, one ray distance and an invalid face velocity.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel IndexedProbe(const DeviceBvh* tree) {
    return Kernel([&] {
        const auto    mesh = tree ? tree->Bind() : Table("mesh");
        const auto    out = Buffer("samples"), i = Tid();
        const auto    corner = i / UInt(10), field = i % UInt(10);
        const auto    id     = Exercised::Apply("mesh_get_index", std::array{mesh, corner});
        auto          value  = Float(id);
        std::uint32_t j      = 1;
        const auto    append = [&](const std::vector<Value>& components) {
            for (auto component : components) {
                value = Select(field < UInt(j++), value, component);
            }
        };
        append(Exercised::ApplyComponents("mesh_get_point", std::array{mesh, corner}));
        append(Exercised::ApplyComponents("mesh_get_velocity", std::array{mesh, corner}));
        const auto velocity = Exercised::ApplyComponents(
            "mesh_eval_velocity",
            std::array{mesh, corner / UInt(3), Constant(0.25f), Constant(0.5f)});
        append(velocity);
        If(i < UInt(60), [&] { out.Store(i, value); });
        If((i ^ UInt(60)) < UInt(1), [&] {
            const auto bvh  = Exercised::Apply("mesh_get_bvh", std::array{mesh});
            const auto zero = Constant(0), half = Constant(0.5f);
            const auto ray =
                MeshQueryRay(bvh, {half, half, zero}, {zero, zero, Constant(1)}, Constant(20));
            out.Store(i, Select(id < UInt(UINT32_MAX), Constant(-1), ray.t_));
        });
        /*
         * A missing face must not turn a zero-filled index read into
         * a valid reference to the first vertex.
         */
        If(UInt(60) < i, [&] {
            out.Store(
                i,
                Select(i < UInt(62), velocity[0], Select(i < UInt(63), velocity[1], velocity[2])));
        });
    });
}

/**
 * @brief Compare live indexed geometry, snapshots and host refits with Warp.
 * @param computer Selected backend.
 * @throws std::runtime_error For inconsistent attributes, failed refits or missing validation.
 */
void TestIndexedMesh(const Computer& computer) {
    /*
     * Two triangles share vertices but have distinct winding order.
     * Strided position storage includes one unused value per row.
     */
    std::array<Point3, 4> points{
        {{0, 0, 2}, {2, 0, 2}, {0, 2, 2}, {2, 2, 2}}
    };
    std::array<Point3, 4> speeds{
        {{1, 0, 2}, {-1, 2, 0}, {3, 1, 0}, {4, 2, -1}}
    };
    std::array<float, 16>        padded{0, 0, 2, 77, 2, 0, 2, 77, 0, 2, 2, 77, 2, 2, 2, 77};
    std::array<float, 12>        velocity{1, 0, 2, -1, 2, 0, 3, 1, 0, 4, 2, -1};
    const auto                   positions = View(padded, {4, 4}).Slice(1, 0, 3);
    const View                   motion(velocity, {4, 3});
    std::array<std::uint32_t, 6> ids{2, 0, 1, 1, 3, 2};
    const DeviceBvh              moving(positions, ids, motion), fixed(positions, ids);
    Bvh                          host(points, ids, speeds);
    const Bvh                    original = host;
    if (moving.Stages()[0].Tables().size() != 1 ||
        std::ranges::any_of(moving.Stages().subspan(1), [](const auto& stage) {
            return !stage.Tables().empty() || !stage.Buffers().empty();
        })) {
        throw std::runtime_error("Repeated indexed geometry transfer");
    }
    auto                  snapshot = computer.BuildBvh(moving);
    const auto            plain    = IndexedProbe();
    const auto            fused    = IndexedProbe(&moving);
    std::ifstream         input("benchmark/parallix/mesh-reference.txt");
    std::array<float, 64> expected{}, actual{};
    const auto            check = [&] {
        for (std::size_t i = 0; i < actual.size(); ++i) {
            Observe("mesh.indexed", actual[i]);
            if (actual[i] != expected[i]) {
                throw std::runtime_error(
                    "Indexed mesh field " + std::to_string(i) + " actual " +
                    std::to_string(actual[i]) + " expected " + std::to_string(expected[i]));
            }
        }
    };
    for (int step = 0; step < 3; ++step) {
        points[1][2] = padded[6] = 2.0f + step;
        speeds[1][2] = velocity[5] = static_cast<float>(step);
        if (step == 1) {
            host.RefitIndexed(points, speeds);
            snapshot.RefitIndexed(points, speeds);
        } else if (step == 2) {
            host     = Bvh(points, ids);
            snapshot = computer.BuildBvh(fixed);
        }
        for (std::size_t i = 0; i < 60; ++i) {
            if (!(input >> expected[i])) {
                throw std::runtime_error("Truncated mesh fixture");
            }
        }
        expected[60] = 2.0f + 0.25f * step;
        actual.fill(-99.0f);
        computer.Run(step == 2 ? fixed : moving, step == 2 ? IndexedProbe(&fixed) : fused, actual);
        check();
        for (const auto* scene : {&host, &snapshot}) {
            actual.fill(-99.0f);
            computer.Run(plain, {actual}, {}, {scene->Words()});
            check();
        }
    }
    /*
     * Invalid topology and missing velocity storage must not partially
     * modify a previously valid tree.
     */
    auto       copy   = original;
    const auto reject = [](const auto& test) {
        try {
            test();
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Invalid indexed mesh accepted");
    };
    reject([&] { copy.RefitIndexed(points); });
    reject([&] { copy.RefitIndexed(std::span(points).first(2), std::span(speeds).first(2)); });
    reject([&] { (void)DeviceBvh(positions, std::span(ids).first(4)); });
    reject([&] { (void)DeviceBvh(positions, ids, View(velocity)); });
    ids[0] = 4;
    reject([&] { (void)DeviceBvh(positions, ids); });
    reject([&] { (void)Bvh(points, ids); });
    if (!std::ranges::equal(copy.Words(), original.Words())) {
        throw std::runtime_error("Failed refit changed the tree");
    }
}

/**
 * @brief Trace through a freshly built hierarchy.
 * @param tree Geometry construction plan.
 * @return Ray parameter, face and intersection count.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel DeviceTrace(const DeviceBvh& tree) {
    return Kernel([&] {
        const auto    scene  = tree.Bind();
        const auto    output = Buffer("result");
        const auto    zero   = Constant(0);
        const Vector3 origin{zero, zero, zero}, direction{zero, zero, Constant(1)};
        const auto    hit   = MeshQueryRay(scene, origin, direction, Constant(20));
        const auto    count = MeshQueryRayCountIntersections(scene, origin, direction);
        output.Store(
            Tid(),
            Select(
                Tid() < UInt(1), hit.t_, Select(Tid() < UInt(2), Float(hit.face_), Float(count))));
    });
}

/**
 * @brief Verify compact topology, device queries and borrowed span launches.
 * @param computer Backend under test.
 * @throws std::runtime_error For inconsistent results.
 */
void TestDeviceBvh(const Computer& computer) {
    TestSpans(computer);
    TestBits(computer);
    TestIndexedMesh(computer);
    /*
     * Sort a non-power-of-two set with duplicates and two constant axes.
     * A host refit over the same input must preserve every packed word.
     */
    std::vector<Bounds> boxes;
    for (int i = 0; i < 67; ++i) {
        const float x = float((i * 13) % 31 - 15);
        boxes.push_back(
            Bounds{
                {{x, -2, -1}, {x + 1, 2, 1}}
        });
    }
    auto       snapshot = computer.BuildBvh(DeviceBvh(boxes));
    const auto words    = snapshot.Words();
    for (auto word : words) {
        ObserveWord("bvh.packed", word);
    }
    if (words.size() != 2 + 8 * 133 || words[0] != 133 || words[1] != 0) {
        throw std::runtime_error("BVH header");
    }
    std::vector<std::size_t> ids(boxes.size());
    std::iota(ids.begin(), ids.end(), 0);
    std::stable_sort(
        ids.begin(), ids.end(), [&](auto a, auto b) { return boxes[a][0][0] < boxes[b][0][0]; });
    std::size_t leaf = 0;
    for (std::size_t i = 0; i < words[0]; ++i) {
        const auto escape = words[2 + 8 * i + 6], id = words[2 + 8 * i + 7];
        if (escape <= i || escape > words[0] ||
            (id && (leaf >= ids.size() || id != 1 + ids[leaf++] || escape != i + 1))) {
            throw std::runtime_error("BVH escape or spatial order");
        }
    }
    const std::vector<std::uint32_t> original(words.begin(), words.end());
    snapshot.Refit(boxes);
    if (leaf != ids.size() || !std::ranges::equal(original, snapshot.Words())) {
        throw std::runtime_error("BVH refit mismatch");
    }
    /*
     * Reuse the recorded query after moving a face in borrowed storage.
     */
    std::vector<Triangle> faces;
    for (float z : {5, 1, 3, 2, 4}) {
        faces.push_back(
            Triangle{
                {{-1, -1, z}, {1, -1, z}, {0, 1, z}}
        });
    }
    const DeviceBvh      tree{std::span<const Triangle>(faces)};
    const auto           query = DeviceTrace(tree);
    std::array<float, 5> out{-7, 0, 0, 0, -7};
    auto                 target = std::span(out).subspan(1, 3);
    computer.Run(tree, query, target, {});
    for (auto value : target) {
        Observe("bvh.ray", value);
    }
    if (out != std::array<float, 5>{-7, 1, 1, 5, -7}) {
        throw std::runtime_error("Fused ray");
    }
    for (auto& point : faces[1]) {
        point[2] = 7;
    }
    computer.Run(tree, query, {target});
    if (out != std::array<float, 5>{-7, 2, 3, 5, -7}) {
        throw std::runtime_error("Fused rebuild");
    }
    const DeviceBvh empty{std::span<const Triangle>{}};
    computer.Run(empty, DeviceTrace(empty), target);
    if (target[0] != 20 || target[2] != 0) {
        throw std::runtime_error("Empty device tree");
    }
    std::array<float, 12> row{-1, 99, -2, 99, -3, 99, 1, 99, 2, 99, 3, 99};
    const DeviceBvh       single{View(row, {1, 12}).Slice(1, 0, 6, 2)};
    const auto            one = computer.BuildBvh(single);
    if (one.Words().size() != 10 || one.Words()[9] != 1 ||
        std::bit_cast<float>(one.Words()[7]) != 3) {
        throw std::runtime_error("Single BVH leaf");
    }
}

/**
 * @brief Time device construction and traversal over a moving set of triangles.
 * @param computer Selected compute adapter.
 * @throws std::runtime_error For a stale or incorrect intersection.
 */
void MeasureDeviceBvh(const Computer& computer) {
    /*
     * Every frame has one triangle on the axis. Move that triangle between
     * submissions to ensure that a stale tree cannot satisfy the check.
     */
    constexpr std::size_t kFaces = 4095;
    std::vector<Triangle> faces(kFaces);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        const float x = float((i * 137) % kFaces) * 3.0f;
        faces[i]      = Triangle{
            {{x - 1, -1, 3}, {x + 1, -1, 3}, {x, 1, 3}}
        };
    }
    const DeviceBvh      tree(faces);
    const auto           query = DeviceTrace(tree);
    std::array<float, 3> result{};
    computer.Run(tree, query, result);
    std::array<double, 11> elapsed{};
    for (std::size_t i = 0; i < elapsed.size(); ++i) {
        const float z = 1 + float(i % 6);
        for (auto& vertex : faces.front()) {
            vertex[2] = z;
        }
        const auto start = std::chrono::steady_clock::now();
        computer.Run(tree, query, result);
        elapsed[i] =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        if (result != std::array<float, 3>{z, 0, 1}) {
            throw std::runtime_error("Moving BVH benchmark");
        }
    }
    std::ranges::sort(elapsed);
    std::cout << "BVH median ms, " << kFaces << " faces, build and query "
              << elapsed[elapsed.size() / 2] << '\n';
}

}  // namespace XOS::Parallix
