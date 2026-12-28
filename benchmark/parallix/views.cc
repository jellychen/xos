/**
 * @file views.cc
 * @brief Compare array indexing, matrix multiplication and ray batches with Warp.
 */

#include "views.h"
#include "comparison.h"

#include <parallix/core/bvh.h>
#include <parallix/core/nodes/query.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/nodes/random.h>
#include <parallix/core/task-graph.h>
#include <parallix/core/view.h>

#include <array>
#include <bit>
#include <cmath>
#include <fstream>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Compare axis and parity classification of a closed mesh.
 * @return Query signs and oriented distance.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel SignedDistance() {
    return Kernel([] {
        const auto mesh      = Table("mesh");
        const auto probes    = Input("probes");
        const auto sign      = Buffer("sign");
        const auto distance  = Buffer("distance");
        const auto parity    = Buffer("parity");
        const auto i         = Tid();
        const auto point     = LoadVector3(probes, i);
        const auto bound     = At(probes, {i, UInt(3)});
        const auto args      = std::array{mesh, point.x_, point.y_, point.z_, bound};
        const auto sample    = Exercised::ApplyComponents("mesh_query_point", args);
        const auto projected = MeshEvalPosition(mesh, sample[2], sample[3], sample[4]);
        const auto single    = Exercised::ApplyComponents("mesh_query_point_sign_parity", args);
        const auto alternate = MeshQueryPointSignParity(mesh, point, bound, 3);
        sign.Store(i, sample[1]);
        Buffer("single").Store(i, single[1]);
        distance.Store(i, sample[1] * Length(projected - point));
        parity.Store(i, alternate.sign_);
    });
}

/**
 * @brief Record every supported geometric sampler on a shared stream.
 * @return A two-dimensional kernel with one output column per component.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel Sampling() {
    return Kernel([] {
        /*
         * Every column replays the same stream. Selecting one component per
         * lane exercises all results without exceeding device binding limits.
         */
        const auto    output = Buffer("samples");
        const auto    state  = RandInit(UInt(31337), Tid(0));
        const auto    column = Tid(1);
        auto          result = Constant(0);
        std::uint32_t offset = 0;
        for (auto name : kSamplers) {
            for (auto component : Exercised::ApplyComponents(name, std::array{state})) {
                result = Select(column < UInt(offset++), result, component);
            }
        }
        output.Store(Tid(), result);
    });
}

/**
 * @brief Record table search, cubic interpolation and discrete sampling.
 * @return A graph with independent array sizes.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel Lookup() {
    return Kernel([] {
        const auto cdf      = Input("cdf");
        const auto keys     = Input("keys");
        const auto lower    = Buffer("lower");
        const auto subrange = Buffer("subrange");
        const auto cubic    = Buffer("cubic");
        const auto sample   = Buffer("sample");
        const auto length   = Buffer("length");
        const auto i        = Tid();
        const auto state    = RandInit(UInt(42), i);
        const auto key      = keys[i];
        lower.Store(i, Float(Exercised::Apply("lower_bound", std::array{cdf, key})));
        subrange.Store(
            i, Float(Exercised::Apply("lower_bound", std::array{cdf, UInt(2), UInt(4), key})));
        cubic.Store(i, Exercised::Apply("smoothstep", std::array{Constant(0), Constant(1), key}));
        sample.Store(i, Float(Exercised::Apply("sample_cdf", std::array{state, cdf})));
        length.Store(i, Float(Exercised::Apply("len", std::array{cdf})));
    });
}

/**
 * @brief Record a matrix product driven by the runtime inner dimension.
 * @return Reusable logical kernel.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel ViewProduct() {
    return Kernel([] {
        /*
         * Output coordinates are independent of both input layouts.
         */
        const auto a   = Input("left");
        const auto b   = Input("right");
        const auto out = Buffer("product");
        const auto row = Tid(0);
        const auto col = Tid(1);
        const auto sum = Local(Constant(0));
        ForRange(Exercised::Apply("len", std::array{b}), [&](Value k) {
            sum.Set(sum.Get() + At(a, {row, k}) * At(b, {k, col}));
        });
        out.Store(Tid(), sum.Get());
    });
}

/**
 * @brief Record nearest, any-hit and intersection count queries over a batch of rays.
 * @return Reusable logical kernel.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel RayBatch() {
    return Kernel([] {
        /*
         * Read origin and direction from a logical N by 6 array. Keep all
         * three results observable for differential verification.
         */
        const auto scene         = Table("scene");
        const auto rays          = Input("rays");
        const auto distance      = Buffer("distance");
        const auto shadow        = Buffer("shadow");
        const auto intersections = Buffer("intersections");
        const auto i             = Tid();
        const auto origin        = LoadVector3(rays, i);
        const auto direction     = LoadVector3(rays, i, 3);
        const auto orientation   = Buffer("orientation");
        const auto hit           = Exercised::ApplyComponents(
            "mesh_query_ray",
            std::array{
                scene,
                origin.x_,
                origin.y_,
                origin.z_,
                direction.x_,
                direction.y_,
                direction.z_,
                Constant(20)});
        orientation.Store(i, hit[1]);
        const auto blocked = Exercised::Apply(
            "mesh_query_ray_anyhit",
            std::array{
                scene,
                origin.x_,
                origin.y_,
                origin.z_,
                direction.x_,
                direction.y_,
                direction.z_,
                Constant(2.5f)});
        const auto count = Exercised::Apply(
            "mesh_query_ray_count_intersections",
            std::array{
                scene, origin.x_, origin.y_, origin.z_, direction.x_, direction.y_, direction.z_});
        distance.Store(i, Select(hit[0], hit[3], Constant(-1)));
        shadow.Store(i, Select(blocked, Constant(1), Constant(0)));
        intersections.Store(i, Float(count));
    });
}

/**
 * @brief Exercise unsigned mesh proximity, interpolation and exact sphere contact.
 * @return Device program producing seven independent outputs.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel MeshContacts() {
    return Kernel([] {
        /*
         * Keep the query positions and signed radii in a separate word table.
         */
        const auto mesh   = Table("mesh");
        const auto probes = Table("probes");
        const auto i      = Tid();
        const auto read   = [&](auto channel) {
            return AsFloat(ReadWord(probes, i * UInt(4) + UInt(channel)));
        };
        const auto point   = MakeVector(read(0), read(1), read(2));
        const auto nearest = Exercised::ApplyComponents(
            "mesh_query_point_no_sign",
            std::array{mesh, point.x_, point.y_, point.z_, Constant(2)});
        const auto farthest = Exercised::ApplyComponents(
            "mesh_query_furthest_point_no_sign",
            std::array{mesh, point.x_, point.y_, point.z_, Constant(3)});
        const auto farPosition = MeshEvalPosition(mesh, farthest[2], farthest[3], farthest[4]);
        const auto position    = Exercised::ApplyComponents(
            "mesh_eval_position", std::array{mesh, nearest[2], nearest[3], nearest[4]});
        const auto normal =
            Exercised::ApplyComponents("mesh_eval_face_normal", std::array{mesh, nearest[2]});
        const auto mask = Local(UInt(0));
        MeshQuerySphere(
            mesh, point, read(3), [&](Value face) { mask.Set(mask.Get() + (UInt(1) << face)); });

        /*
         * Observe the same projections as the reference kernel on hits and misses.
         */
        const auto zero = Constant(0);
        Buffer("face").Store(i, Select(nearest[0], Float(nearest[2]), Constant(-1)));
        Buffer("u").Store(i, nearest[3]);
        Buffer("v").Store(i, nearest[4]);
        Buffer("distance")
            .Store(
                i,
                Select(
                    nearest[0],
                    Length(MakeVector(position[0], position[1], position[2]) - point),
                    zero));
        Buffer("normal").Store(i, Select(nearest[0], normal[2], zero));
        Buffer("far").Store(i, Select(farthest[0], Length(farPosition - point), zero));
        Buffer("mask").Store(i, Float(mask.Get()));
    });
}

namespace {

/**
 * @brief Compare one value to the next scalar in the Warp fixture.
 * @param reference Ordered reference values.
 * @param actual Observed value from the selected backend.
 * @param tolerance Absolute allowance for device transcendental approximations.
 * @throws std::runtime_error For missing or different values.
 */
void Compare(std::ifstream& reference, float actual, float tolerance = 0.00001f) {
    Observe("views", actual);
    float expected = 0;
    if (!(reference >> expected) || !(std::abs(actual - expected) < tolerance)) {
        throw std::runtime_error(
            "View mismatch " + std::to_string(actual) + " vs " + std::to_string(expected));
    }
}

/**
 * @brief Check view slicing, counter-based indexing and replay using fresh bindings.
 * @param computer Execution device under test.
 * @throws std::runtime_error For unexpected array values.
 */
void TestLayouts(const Computer& computer) {
    /*
     * Rebind the same graph in both directions across the dense and guarded
     * variants. Out-of-range indices must not read stale upload memory.
     */
    const auto           copy = Kernel([] {
        const auto x = Input("source");
        const auto y = Buffer("target");
        const auto i = Tid();
        y.Store(i, x[i]);
    });
    std::array<float, 6> x{1, 2, 3, 4, 5, 6}, y{};
    computer.Run(copy, {x, y});
    if (x != y) {
        throw std::runtime_error("Dense copy");
    }
    computer.Run(copy, {View(x).Flip(0).Slice(0, 1, 3, 2), View(y)});
    if (y != std::array<float, 6>{5, 3, 1, 0, 0, 0}) {
        throw std::runtime_error("Short reverse slice");
    }
    computer.Run(copy, {View(x).Slice(0, 6, 0), View(y)});
    if (y != std::array<float, 6>{}) {
        throw std::runtime_error("Empty view read");
    }
    computer.Run(copy, {View(x, {2, 3}).Slice(0, 1, 1).Broadcast(0, 2), View(y, {2, 3})});
    if (y != std::array<float, 6>{4, 5, 6, 4, 5, 6}) {
        throw std::runtime_error("Broadcast");
    }
    computer.Run(copy, {View(x), View(y)});
    if (x != y) {
        throw std::runtime_error("Stale strided pipeline");
    }

    /*
     * Logical coordinates and flat gathers must agree across four axes.
     * An invalid inner coordinate must not spill into the following row.
     */
    const auto            gather = Kernel([] {
        const auto input = Input("input");
        const auto out   = Buffer("output");
        const auto index = Tid();
        const auto bad   = At(input, {UInt(0), UInt(0), UInt(0), UInt(3)});
        out.Store(index, input[Size(input) - UInt(1) - index] + bad);
    });
    std::array<float, 24> values{};
    std::iota(values.begin(), values.end(), 1.0f);
    computer.Run(gather, {View(values, {2, 2, 2, 3}).Flip(1).Transpose(0, 2), View(y)});
    if (y != std::array<float, 6>{18, 17, 16, 6, 5, 4}) {
        throw std::runtime_error("Four-dimensional gather");
    }

    /*
     * Strided copy-back preserves padding across multiple task boundaries.
     */
    const auto            scale = Kernel([] {
        const auto target = Buffer("target");
        const auto i      = Tid();
        target.Store(i, target[i] * 2.0f);
    });
    const TaskGraph       tasks{copy, scale};
    std::array<float, 12> padded{};
    padded.fill(-1);
    const auto output = View(padded, {2, 6}).Slice(1, 1, 3, 2).Flip(0);
    computer.Run(tasks, {View(x, {2, 3}), output});
    if (padded != std::array<float, 12>{-1, 8, -1, 10, -1, 12, -1, 2, -1, 4, -1, 6}) {
        throw std::runtime_error("Task view padding");
    }
}

}

/**
 * @brief Check dense and strided layouts against Warp and native expectations.
 * @param computer Execution device under test.
 * @throws std::runtime_error For invalid results or absent fixtures.
 */
void TestViews(const Computer& computer) {
    TestLayouts(computer);

    /*
     * Multiply a transposed matrix by a column slice and write into a
     * transposed destination. Compare in logical row-major order.
     */
    std::ifstream         reference("benchmark/parallix/view-reference.txt");
    std::array<float, 12> a{}, b{};
    std::iota(a.begin(), a.end(), 0.0f);
    b = a;
    std::array<float, 8> result{};
    const auto           product = ViewProduct();
    computer.Run(
        product,
        {View(a, {3, 4}).Transpose(),
         View(b, {3, 4}).Slice(1, 1, 2, 2),
         View(result, {2, 4}).Transpose()});
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 2; ++col) {
            Compare(reference, result[col * 4 + row]);
        }
    }

    /*
     * Include a zero-length reduction and verify no reads or stale values.
     */
    std::array<float, 0> empty{};
    computer.Run(product, {View(empty, {4, 0}), View(empty, {0, 2}), View(result, {4, 2})});
    if (result != std::array<float, 8>{}) {
        throw std::runtime_error("Empty inner dimension");
    }

    /*
     * The physical input stores six planes. The kernel reads one logical
     * ray per row, including an origin on a face and one between faces.
     */
    constexpr std::size_t        kRays = 257;
    std::array<float, kRays * 6> channels{};
    for (std::size_t i = 0; i < kRays; ++i) {
        channels[i]             = (float(i % 17) - 8) / 6.0f;
        channels[kRays + i]     = 0.125f;
        channels[2 * kRays + i] = -float(i % 5) * 0.25f;
        channels[5 * kRays + i] = i % 7 == 0 ? -1.0f : 1.0f;
    }
    for (std::size_t i = 0; i < 2; ++i) {
        channels[i]             = 0;
        channels[kRays + i]     = 0;
        channels[2 * kRays + i] = float(i + 2);
        channels[5 * kRays + i] = i == 0 ? 1.0f : -1.0f;
    }
    const std::array<Triangle, 2> faces{
        Triangle{Point3{-1, -1, 2}, Point3{1, -1, 2}, Point3{0, 1, 2}},
        Triangle{Point3{-2, -2, 4}, Point3{2, -2, 4}, Point3{0, 2, 4}}
    };
    const Bvh                scene(faces);
    std::array<float, kRays> distance{}, shadow{}, intersections{}, orientation{};
    computer.Run(
        RayBatch(),
        {View(channels, {6, kRays}).Transpose(),
         View(distance),
         View(shadow),
         View(intersections),
         View(orientation)},
        {},
        {scene.Words()});
    for (std::size_t i = 0; i < kRays; ++i) {
        Compare(reference, distance[i]);
        Compare(reference, shadow[i]);
        Compare(reference, intersections[i]);
        Compare(reference, orientation[i]);
    }

    /*
     * Cover both orientations, a degenerate segment, a strict distance cutoff,
     * and closed contacts that would be missed by open sphere tests.
     */
    const std::array<Triangle, 3> triangles{
        Triangle{Point3{0, 0, 0}, Point3{2, 0, 0}, Point3{0, 2, 0}},
        Triangle{Point3{0, 0, 3}, Point3{0, 2, 3}, Point3{2, 0, 3}},
        Triangle{Point3{4, 0, 0}, Point3{5, 0, 0}, Point3{6, 0, 0}}
    };
    const Bvh                               mesh(triangles);
    constexpr std::size_t                   kSamples = 12;
    std::array<std::uint32_t, kSamples * 4> probes{};
    for (auto& word : probes) {
        float value = 0;
        if (!(reference >> value)) {
            throw std::runtime_error("Missing mesh probe");
        }
        word = std::bit_cast<std::uint32_t>(value);
    }
    std::array<std::array<float, kSamples>, 7> outputs{};
    std::array<std::span<float>, 7>            arrays{};
    for (std::size_t i = 0; i < arrays.size(); ++i) {
        arrays[i] = outputs[i];
    }
    const std::array<std::span<const std::uint32_t>, 2> tables{mesh.Words(), probes};
    computer.Run(MeshContacts(), Dispatch{kSamples, arrays, {}, {}, tables});
    for (std::size_t i = 0; i < kSamples; ++i) {
        for (const auto& output : outputs) {
            Compare(reference, output[i]);
        }
    }

    /*
     * Duplicates, a bounded subrange and keys outside the support distinguish
     * Warp's clamped search from the STL insertion-point convention.
     */
    std::array<float, 5>                cdf{0.125f, 0.5f, 0.5f, 0.75f, 1};
    std::array<float, 9>                keys{-1, 0, 0.125f, 0.25f, 0.5f, 0.6f, 0.9f, 1, 2};
    std::array<std::array<float, 9>, 5> results{};
    const auto                          lookup = Lookup();
    computer.Run(
        lookup,
        {View(cdf),
         View(keys),
         View(results[0]),
         View(results[1]),
         View(results[2]),
         View(results[3]),
         View(results[4])});
    for (std::size_t i = 0; i < keys.size(); ++i) {
        for (const auto& output : results) {
            Compare(reference, output[i]);
        }
    }
    const auto emptySearch = Kernel([] {
        const auto sorted = Input("sorted");
        const auto out    = Buffer("out");
        out.Store(Tid(), Float(LowerBound(sorted, Constant(1))));
    });
    computer.Run(emptySearch, {View(empty), View(keys)});
    if (keys != std::array<float, 9>{}) {
        throw std::runtime_error("Empty lower bound");
    }
    /*
     * Each row checks the complete stream, including its final coordinates.
     */
    std::array<float, 32 * 23> points{};
    computer.Run(Sampling(), {View(points, {32, 23})});
    for (std::size_t i = 0; i < points.size(); ++i) {
        /*
         * Preserve the tight bound on triangle, square and cube coordinates.
         * Angular samples use the same bound as the sphere direction fixture.
         */
        const auto col     = i % 23;
        const auto angular = (col >= 2 && col < 6) || (col >= 8 && col < 20);
        Compare(reference, points[i], angular ? 0.0005f : 0.00001f);
    }

    /*
     * Use an outward-oriented closed cube, including an exact cutoff and
     * an interior point with no face inside its distance bound.
     */
    const std::array<Point3, 8> corners{
        {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}}
    };
    constexpr std::array     indices{0, 3, 2, 0, 2, 1, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4,
                                     2, 3, 7, 2, 7, 6, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
    std::array<Triangle, 12> cube{};
    for (std::size_t i = 0; i < indices.size(); ++i) {
        cube[i / 3][i % 3] = corners[indices[i]];
    }
    const Bvh             solid(cube);
    std::array<float, 32> positions{};
    for (auto& x : positions) {
        if (!(reference >> x)) {
            throw std::runtime_error("Missing classification probe");
        }
    }
    std::array<float, 8> signs{}, distances{}, parity{}, single{};
    computer.Run(
        SignedDistance(),
        {View(positions, {8, 4}), View(signs), View(distances), View(parity), View(single)},
        {},
        {solid.Words()});
    for (std::size_t i = 0; i < signs.size(); ++i) {
        Compare(reference, signs[i]);
        Compare(reference, distances[i]);
        Compare(reference, parity[i]);
        Compare(reference, single[i]);
    }
}

}  // namespace XOS::Parallix
