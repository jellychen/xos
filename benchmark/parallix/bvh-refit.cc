/**
 * @file bvh-refit.cc
 * @brief Check device updates against host refits of the same original preorder tree.
 */

#include <parallix/core/computer.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/mesh-view.h>
#include <parallix/core/nodes/query.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <random>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Require an invalid layout to fail before writing shared storage.
 * @param submit Operation expected to reject its arguments.
 * @throws std::runtime_error On accidental acceptance.
 */
void Reject(const auto& submit) {
    try {
        submit();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Accepted invalid resident refit");
}

/**
 * @brief Pack nested arrays without accessing memory across C++ subobject boundaries.
 * @param data Contiguous points, triangles or boxes.
 * @return Raw coordinate values in logical order.
 */
std::vector<float> Pack(const auto& data) {
    const auto         source = std::as_bytes(std::span(data));
    std::vector<float> values(source.size() / sizeof(float));
    if (!source.empty()) {
        std::memcpy(values.data(), source.data(), source.size());
    }
    return values;
}

/**
 * @brief Compare topology, primitive IDs, attributes and all bound bits.
 * @param tree Updated hierarchy.
 * @param expected CPU snapshot updated without changing its original order.
 * @return Compared word count.
 * @throws std::runtime_error On the first changed bit pattern.
 */
std::size_t Compare(const ResidentBvh& tree, const Bvh& expected) {
    const auto actual = tree.Get();
    const auto a = actual.Words(), b = expected.Words();
    if (a.size() != b.size()) {
        throw std::runtime_error("Changed packed length");
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i] != b[i]) {
            throw std::runtime_error(
                "Refit word " + std::to_string(i) + " got " + std::to_string(a[i]) + " expected " +
                std::to_string(b[i]));
        }
    }
    return a.size();
}

/**
 * @brief Cover empty, singleton, even and incomplete levels with moving boxes.
 * @param computer General compute queue.
 * @return Number of verified words.
 */
std::size_t Boxes(const Computer& computer) {
    std::mt19937 rng(183742);
    std::size_t  words = 0;
    for (auto count : {0u, 1u, 2u, 3u, 8u, 17u, 65u, 127u, 1025u}) {
        std::vector<Bounds> boxes(count);
        const auto          tree      = computer.Build(DeviceBvh(boxes));
        auto                reference = tree.Get();
        for (unsigned frame = 0; frame < 3; ++frame) {
            for (auto& box : boxes) {
                for (unsigned axis = 0; axis < 3; ++axis) {
                    const auto x = static_cast<int>(rng() % 8192) - 4096;
                    box[0][axis] = float(x) * 0.125f;
                    box[1][axis] = box[0][axis] + float(rng() % 256);
                }
                if (!frame) {
                    box[0][0] = box[1][0] = (rng() & 1) ? -0.f : 0.f;
                }
            }
            reference.Refit(boxes);
            computer.Refit(tree, computer.Upload(Pack(boxes)));
            words += Compare(tree, reference);
        }
    }
    return words;
}

/**
 * @brief Update compact indexed faces and unused vertices from strided and dense arrays.
 * @param computer General compute queue.
 * @return Number of verified words.
 */
std::size_t Indexed(const Computer& computer) {
    std::size_t words = 0;
    for (auto faces : {0u, 1u, 9u}) {
        std::array<Point3, 5>      points{}, velocities{};
        std::vector<std::uint32_t> indices(3 * faces);
        for (unsigned i = 0; i < indices.size(); ++i) {
            indices[i] = i % 4;
        }
        auto               xyz = Pack(points), speed = Pack(velocities);
        const View         positions(xyz, {5, 3}), motion(speed, {5, 3});
        const auto         tree      = computer.Build(DeviceBvh(positions, indices, motion));
        auto               reference = tree.Get();
        std::vector<float> padded(30, 999.f);
        for (unsigned i = 0; i < points.size(); ++i) {
            points[i]     = {i % 2 ? -0.f : 0.f, float(3 - i * 0.5f), float(i * i)};
            velocities[i] = {-float(i), float(i + 3), -7.f};
            for (unsigned j = 0; j < 3; ++j) {
                padded[6 * i + 2 * j] = points[i][j];
            }
        }
        const auto x = computer.Upload(padded).Reshape({5, 6}).Slice(1, 0, 3, 2);
        const auto v = computer.Upload(Pack(velocities)).Reshape({5, 3});
        Reject([&] { computer.Refit(tree, x); });
        Reject([&] { computer.Refit(tree, x, v.Reshape({3, 5})); });
        words += Compare(tree, reference);
        reference.RefitIndexed(points, velocities);
        computer.Refit(tree, x, v);
        words += Compare(tree, reference);

        /*
         * Both bindings can safely read one allocation. Original indices
         * and the unused final vertex must survive another update.
         */
        reference.RefitIndexed(points, points);
        computer.Refit(tree, x, x);
        words += Compare(tree, reference);
    }
    const View empty(std::span<float>{}, {0, 3});
    const auto scene = computer.Build(DeviceBvh(empty, std::span<const std::uint32_t>{}));
    computer.Refit(scene, computer.Zeros(0));
    const auto zero = scene.Get();
    if (zero.Words().size() != 3 ||
        std::ranges::any_of(zero.Words(), [](auto x) { return x != 0; })) {
        throw std::runtime_error("Bad empty indexed header");
    }
    return words + 3;
}

/**
 * @brief Measure graph reuse separately from device compilation and execution.
 * @throws std::runtime_error If layout changes reuse stale programs.
 */
void CheckPrograms() {
    /*
     * Alternate layouts for cold recordings. Keep both data sets live
     * and change the underlying addresses on every warm iteration.
     */
    constexpr unsigned    kTrials = 64;
    std::vector<Bounds>   boxes(257), other(257);
    std::vector<Triangle> mesh(257);
    const DeviceBvh       first(boxes), second(other);
    if (first.Stages().size() != 5 || first.Stages().data() != second.Stages().data()) {
        throw std::runtime_error("Equal layouts recorded twice");
    }
    const DeviceBvh changed(mesh);
    if (changed.Stages().data() == first.Stages().data()) {
        throw std::runtime_error("Incompatible layouts share programs");
    }
    /*
     * A cache hit can take less than one clock tick. Batch hits, include
     * destruction of each temporary plan, and normalize before sorting.
     */
    constexpr unsigned kBatch = 1024;
    const auto         time   = [&](bool cold) {
        const auto                  repetitions = cold ? 1u : kBatch;
        std::array<double, kTrials> samples;
        for (unsigned i = 0; i < kTrials; ++i) {
            if (cold) {
                (void)DeviceBvh(mesh);
            }
            const auto begin = std::chrono::steady_clock::now();
            for (unsigned j = 0; j < repetitions; ++j) {
                const DeviceBvh current((i + j) % 2 ? boxes : other);
                if (current.Stages().size() != 5) {
                    throw std::runtime_error("Incomplete BVH stage cache");
                }
            }
            samples[i] =
                std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin)
                    .count() /
                repetitions;
        }
        std::ranges::sort(samples);
        return samples[kTrials / 2];
    };
    const auto cold = time(true), warm = time(false);
    std::cout << "BVH plan median us cold=" << cold << " warm=" << warm << " trials=" << kTrials
              << " warm_batch=" << kBatch << std::endl;
}

/**
 * @brief Build from native attributes and compare all words to the same host inputs.
 * @param computer Selected device.
 * @param gpu Whether direct bindings are tracked for this executor.
 * @return Number of compared words.
 * @throws std::runtime_error For an unexpected transfer, alias or changed result.
 */
std::size_t DirectBuild(const Computer& computer, bool gpu) {
    /*
     * Two strided read-only attributes share one interleaved allocation.
     * Unused vertices must be preserved even for an empty index table.
     */
    std::vector<float> packed, points, velocities;
    for (unsigned i = 0; i < 13; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            const auto x = float((i * 5 + j * 3) % 17) - 8.f;
            const auto v = -float(i * 3 + j);
            packed.insert(packed.end(), {x, v});
            points.push_back(x);
            velocities.push_back(v);
        }
    }
    const auto       data = computer.Upload(packed).Reshape({13, 6});
    const auto       x = data.Slice(1, 0, 3, 2), v = data.Slice(1, 1, 3, 2);
    const View       xyz(points, {13, 3}), speeds(velocities, {13, 3});
    const std::array indices{4u, 2u, 8u, 0u, 1u, 2u, 3u, 3u, 4u, 8u, 10u, 0u};
    const auto       before = computer.ArrayTransfers();
    const auto       moving = computer.Build(x, indices, v);
    const auto       fixed  = computer.Build(x, indices);
    const auto       unused = computer.Build(x, {}, v);
    const auto       after  = computer.ArrayTransfers();
    if (after.uploaded_bytes_ != before.uploaded_bytes_ ||
        after.downloaded_bytes_ != before.downloaded_bytes_ ||
        (gpu && (after.device_bindings_ - before.device_bindings_ != 6 ||
                 after.submissions_ - before.submissions_ != 3))) {
        throw std::runtime_error("Unexpected indexed build staging");
    }
    /*
     * Re-record with two different topology tables of equal length. The
     * programs can be shared, but all corner IDs must follow this launch.
     */
    auto alternate = indices;
    std::ranges::reverse(alternate);
    const auto original  = computer.Build(x, indices, v);
    const auto reordered = computer.Build(x, alternate, v);
    /*
     * Alternate host and resident topology at identical layout. Read every
     * other word so stale bindings and contiguous-only loads are observable.
     */
    std::vector<std::uint32_t> padded;
    for (auto id : indices) {
        padded.insert(padded.end(), {UINT32_MAX, id});
    }
    const auto ids        = computer.UploadIndices(padded).Reshape({4, 6}).Slice(1, 1, 3, 2);
    const auto start      = computer.ArrayTransfers();
    const auto dynamic    = computer.BuildIndexed(x, ids, v);
    const auto stationary = computer.BuildIndexed(x, ids);
    const auto end        = computer.ArrayTransfers();
    if (end.downloaded_bytes_ != start.downloaded_bytes_ ||
        end.uploaded_bytes_ != start.uploaded_bytes_ ||
        (gpu && (end.device_bindings_ - start.device_bindings_ != 6 ||
                 end.submissions_ - start.submissions_ != 2))) {
        throw std::runtime_error("Unexpected device topology staging");
    }
    /*
     * Build a second topology from explicit IR and overwrite the source
     * before retrieving either snapshot.
     */
    IR::Builder graph;
    const auto  output = graph.Add({Op::BUFFER, {}, "indices"});
    const auto  lane   = graph.Add({Op::TID});
    const auto  bits   = graph.Add({Op::AS_FLOAT, {lane}});
    (void)graph.Add({
        Op::STORE, {output, lane, bits}
    });
    const auto generated = computer.Zeros(12);
    computer.Run(graph.Compile(), generated);
    const auto   sequential = computer.BuildIndexed(x, generated);
    const Kernel overwrite([] { Buffer("data").Store(Tid(), Constant(-809)); });
    computer.Run(overwrite, generated);
    computer.Run(overwrite, data);
    auto words = Compare(moving, computer.BuildBvh(DeviceBvh(xyz, indices, speeds)));
    words += Compare(dynamic, computer.BuildBvh(DeviceBvh(xyz, indices, speeds)));
    words += Compare(stationary, computer.BuildBvh(DeviceBvh(xyz, indices)));
    const std::array order{0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u};
    words += Compare(sequential, computer.BuildBvh(DeviceBvh(xyz, order)));
    words += Compare(original, computer.BuildBvh(DeviceBvh(xyz, indices, speeds)));
    words += Compare(reordered, computer.BuildBvh(DeviceBvh(xyz, alternate, speeds)));
    words += Compare(fixed, computer.BuildBvh(DeviceBvh(xyz, indices)));
    words += Compare(unused, computer.BuildBvh(DeviceBvh(xyz, {}, speeds)));

    /*
     * Reject invalid shape, topology and storage ownership before execution.
     */
    const Computer other(Backend::CPU);
    Reject([&] { (void)computer.BuildIndexed(x, other.Zeros(3)); });
    Reject([&] { (void)computer.BuildIndexed(x, data); });
    Reject([&] { (void)computer.BuildIndexed(x, computer.Zeros(2)); });
    Reject([&] { (void)computer.BuildIndexed(x, ids, data); });
    Reject([&] { (void)computer.UploadIndices(std::array{0u, 1u}); });
    /*
     * A valid first triangle would hit. An invalid last corner must suppress
     * the whole mesh, including attributes, even after a subsequent refit.
     */
    const auto triangle = computer.Upload({-1, -1, 1, 1, -1, 1, 0, 1, 1}).Reshape({3, 3});
    const auto result   = computer.Zeros(1);
    for (auto bad : {3u, UINT32_MAX}) {
        const auto invalid = computer.BuildIndexed(
            triangle, computer.UploadIndices(std::array{0u, 1u, 2u, 0u, 1u, bad}));
        computer.Refit(invalid, triangle);
        const Kernel probe([&] {
            const auto scene = invalid.Bind(), z = Constant(0);
            const auto hit  = MeshQueryRay(scene, {z, z, z}, {z, z, Constant(1)}, Constant(4));
            const auto mesh = MeshGet(scene);
            Buffer("result").Store(
                Tid(),
                Select(
                    hit.hit_,
                    Constant(2),
                    Select(UInt(0) < mesh.point_count_, Constant(3), Constant(1))));
        });
        computer.Run(invalid, probe, result);
        if (result.Get().at(0) != 1.f) {
            throw std::runtime_error("Invalid topology remained visible");
        }
        Reject([&] { (void)invalid.Get(); });
    }
    Reject([&] { (void)computer.Build(x); });
    Reject([&] { (void)computer.Build(data.Reshape({78})); });
    Reject([&] { (void)computer.Build(x, std::array{0u, 1u, 13u}); });
    Reject([&] { (void)computer.Build(x, std::array{0u, 1u}); });
    Reject([&] { (void)computer.Build(x, indices, data); });
    Reject([&] { (void)other.Build(data); });
    Reject([&] { (void)other.Build(x, indices); });
    Reject([&] { (void)computer.Build(x, indices, other.Zeros(39).Reshape({13, 3})); });
    const auto empty = computer.Zeros(0);
    words += Compare(computer.Build(empty.Reshape({0, 9})), Bvh(std::span<const Triangle>{}));
    words += Compare(computer.Build(empty.Reshape({0, 6})), Bvh(std::span<const Bounds>{}));
    return words;
}

/**
 * @brief Test ordered simulation, refit and traversal without intermediate host reads.
 * @param computer Device under test.
 * @throws std::runtime_error On changed words or unexpected transfers.
 */
void Check(const Computer& computer) {
    const auto name = Name(computer.Target().backend_);
    std::cout << "Checking refit " << name << std::endl;
    auto                  words  = Boxes(computer) + Indexed(computer);
    constexpr unsigned    kCount = 257, kRuns = 16;
    std::vector<Triangle> faces(kCount);
    for (unsigned i = 0; i < kCount; ++i) {
        const float z = float(kCount - i);
        faces[i]      = Triangle{
            Point3{-1, -1, z},
            Point3{ 1, -1, z},
            Point3{ 0,  1, z}
        };
    }
    const auto backend = computer.Target().backend_;
    const auto gpu =
        backend != Backend::CPU && backend != Backend::CPU_JIT && backend != Backend::CPP_JIT_LLVM;
    const auto directWords = DirectBuild(computer, gpu);
    const auto points      = computer.Zeros(kCount * 9).Reshape({kCount, 9});
    const auto result      = computer.Zeros(1);

    /*
     * Generate a depth stack entirely on the device. No host geometry
     * upload is needed for the build, first ray, deformation or refit.
     */
    const Kernel generate([] {
        const auto i = Tid(), column = i % UInt(9);
        const auto x = Select(
            column < UInt(3), Constant(-1), Select(column < UInt(6), Constant(1), Constant(0)));
        const auto y = Select(column < UInt(6), Constant(-1), Constant(1));
        const auto z = Float(UInt(kCount) - i / UInt(9));
        Buffer("xyz").Store(
            i, Select(column % UInt(3) < UInt(1), x, Select(column % UInt(3) < UInt(2), y, z)));
    });
    const auto   created = computer.ArrayTransfers();
    computer.Run(generate, points);
    const auto   tree = computer.Build(points), alias = tree;
    const Kernel move([] {
        const auto x = Buffer("xyz"), i = Tid();
        x.Store(i, x[i] + Select(i % UInt(3) < UInt(2), Constant(0), Constant(1)));
    });
    const Kernel ray([&] {
        const auto scene = alias.Bind(), z = Constant(0);
        const auto hit = MeshQueryRay(scene, {z, z, z}, {z, z, Constant(1)}, Constant(512));
        Buffer("result").Store(Tid(), Select(hit.hit_, hit.t_, Constant(-1)));
    });
    computer.Run(alias, ray, result);
    const auto queried = computer.ArrayTransfers();
    if (queried.downloaded_bytes_ != created.downloaded_bytes_ ||
        queried.uploaded_bytes_ != created.uploaded_bytes_ ||
        (gpu && (queried.submissions_ - created.submissions_ != 3 ||
                 queried.device_bindings_ - created.device_bindings_ != 5)) ||
        result.Get().at(0) != 1.f) {
        throw std::runtime_error("Unexpected generated scene transfer or first hit");
    }
    auto       reference      = computer.BuildBvh(DeviceBvh(faces));
    const auto generatedWords = Compare(tree, reference);
    std::cout << "Device build passed " << name << " words=" << directWords + generatedWords
              << " generated_bindings=" << queried.device_bindings_ - created.device_bindings_
              << " upload=0 download=0" << std::endl;
    Reject([&] { computer.Refit(tree, result); });
    Reject([&] { computer.Refit(tree, points, points); });
    const Computer other(Backend::CPU);
    Reject([&] { other.Refit(tree, points); });
    Reject([&] { computer.Refit(tree, other.Zeros(points.Size())); });
    computer.Run(move, points);
    computer.Refit(tree, points);
    computer.Run(alias, ray, result);
    if (result.Get().at(0) != 2.f) {
        throw std::runtime_error("Stale shared tree after refit");
    }
    const auto before = computer.ArrayTransfers();
    const auto begin  = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < kRuns; ++i) {
        computer.Run(move, points);
        computer.Refit(tree, points);
        computer.Run(alias, ray, result);
    }
    computer.Synchronize();
    const auto micros =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count();
    const auto after = computer.ArrayTransfers();
    if (after.downloaded_bytes_ != before.downloaded_bytes_ ||
        after.uploaded_bytes_ != before.uploaded_bytes_ ||
        (gpu && (after.submissions_ - before.submissions_ != 3 * kRuns ||
                 after.device_bindings_ - before.device_bindings_ != 5 * kRuns))) {
        throw std::runtime_error("Unexpected refit staging or submission count");
    }
    if (result.Get().at(0) != float(2 + kRuns)) {
        throw std::runtime_error("Wrong updated ray distance");
    }
    for (auto& face : faces) {
        for (auto& point : face) {
            point[2] += float(1 + kRuns);
        }
    }
    reference.Refit(faces);
    words += Compare(alias, reference);
    std::cout << "Refit passed " << name << " words=" << words << " frames=" << kRuns
              << " submissions=" << after.submissions_ - before.submissions_
              << " bindings=" << after.device_bindings_ - before.device_bindings_
              << " upload=0 download=0 us/frame=" << micros / kRuns << std::endl;
}
}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run on each general compute device with persistent storage.
 * @return Nonzero on the first discrepancy.
 */
int main() {
    using namespace XOS::Parallix;
    try {
        CheckPrograms();
        for (const auto& device : Devices()) {
            if (!IsTensorBackend(device.backend_)) {
                const Computer computer(device);
                if (computer.SupportsDeviceArrays()) {
                    Check(computer);
                }
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
    return 0;
}
