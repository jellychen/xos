/**
 * @file resident-bvh.cc
 * @brief Check shared hierarchy lifetime, transfers and repeated ray launches.
 */

#include <parallix/core/computer.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/query.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Enforce early rejection without modifying any resident output.
 * @param attempt Malformed submission.
 * @throws std::runtime_error When the submission is accepted.
 */
void Reject(const auto& attempt) {
    try {
        attempt();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Invalid resident BVH launch accepted");
}

/**
 * @brief Construct a known depth stack with unsorted triangle IDs.
 * @param count Positive primitive count.
 * @return Owned source positions.
 */
std::vector<Triangle> Geometry(unsigned count) {
    std::vector<Triangle> faces;
    for (unsigned i = 0; i < count; ++i) {
        const float z = float(1 + (i * 13 + 5) % count);
        faces.push_back(
            Triangle{
                Point3{-1, -1, z},
                Point3{ 1, -1, z},
                Point3{ 0,  1, z}
        });
    }
    return faces;
}

/**
 * @brief Trace both hits and misses through an immutable hierarchy.
 * @param tree Retained scene.
 * @param options Common optimizer policy.
 * @return Independent node and explicit IR queries.
 * @throws std::logic_error For invalid declarations.
 */
std::array<Kernel, 2> Programs(const ResidentBvh& tree, KernelOptions options) {
    const auto typed = Kernel(
        [&] {
            const auto scene = tree.Bind(), x = Input("x"), out = Buffer("distance");
            const auto zero = Constant(0), i = Tid();
            const auto hit =
                MeshQueryRay(scene, {x[i], zero, zero}, {zero, zero, Constant(1)}, Constant(1000));
            out.Store(i, Select(hit.hit_, hit.t_, Constant(-1)));
        },
        options);
    IR::Builder g;
    const auto  scene = tree.Bind(g), x = g.Add({Op::INPUT, {}, "x"});
    const auto  out = g.Add({Op::BUFFER, {}, "distance"}), i = g.Add({Op::TID}), z = g.Float(0);
    const auto  origin = g.Add({
        Op::LOAD, {x, i}
    });
    const auto  hit =
        g.Call("mesh_query_ray", {scene, origin, z, z, z, z, g.Float(1), g.Float(1000)}, 9);
    const auto distance = g.Add({
        Op::SELECT, {g.Result(hit, 0), g.Result(hit, 3), g.Float(-1)}
    });
    g.Add({
        Op::STORE, {out, i, distance}
    });
    return {typed, g.Compile(options)};
}

/**
 * @brief Check repeated launches, owner isolation and explicit readback.
 * @param computer One general-purpose device.
 * @throws std::runtime_error For incorrect hits, stale storage or extra transfers.
 */
void Check(const Computer& computer) {
    constexpr unsigned kLanes = 257, kRuns = 32;
    const auto         backend = computer.Target().backend_;
    const bool         gpu =
        backend != Backend::CPU && backend != Backend::CPU_JIT && backend != Backend::CPP_JIT_LLVM;
    std::vector<float> origin(kLanes);
    for (unsigned i = 0; i < kLanes; ++i) {
        origin[i] = i % 2 ? 4.f : 0.f;
    }
    const auto x = computer.Upload(origin), out = computer.Zeros(kLanes);
    const auto before = computer.ArrayTransfers();

    /*
     * All geometry, build programs and original handles expire before
     * traversal. The returned copy must still retain the built scene.
     */
    const auto tree = [&] {
        const auto source = Geometry(67);
        const auto built  = computer.Build(DeviceBvh(source));
        const auto copy   = built;
        return copy;
    }();
    const auto afterBuild = computer.ArrayTransfers();
    if (afterBuild.downloaded_bytes_ != before.downloaded_bytes_ ||
        (gpu && (afterBuild.submissions_ - before.submissions_ != 1 ||
                 afterBuild.device_bindings_ - before.device_bindings_ != 1))) {
        throw std::runtime_error("Expected one retained build allocation");
    }
    const auto optimized = Programs(tree, {}), raw = Programs(tree, {.optimize_ = false});
    const auto verify = [&](const std::vector<float>& values) {
        for (unsigned i = 0; i < kLanes; ++i) {
            if (values.at(i) != (i % 2 ? -1.f : 1.f)) {
                throw std::runtime_error("Wrong retained mesh ray");
            }
        }
    };
    const std::array bindings{x, out};
    for (const auto* pair : {&optimized, &raw}) {
        for (const auto& kernel : *pair) {
            computer.Run(tree, kernel, bindings);
            verify(out.Get());
        }
    }

    /*
     * Measure warm execution separately from compilation. Synchronization
     * establishes elapsed time without downloading the tree or the output.
     */
    const auto start = computer.ArrayTransfers();
    const auto time  = std::chrono::steady_clock::now();
    for (unsigned run = 0; run < kRuns; ++run) {
        computer.Run(tree, optimized[run % 2], {x, out});
    }
    computer.Synchronize();
    const auto elapsed =
        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - time).count();
    const auto end = computer.ArrayTransfers();
    if (end.uploaded_bytes_ != start.uploaded_bytes_ ||
        end.downloaded_bytes_ != start.downloaded_bytes_ ||
        (gpu && (end.submissions_ - start.submissions_ != kRuns ||
                 end.device_bindings_ - start.device_bindings_ != 3 * kRuns))) {
        throw std::runtime_error("Retained traversal unexpectedly staged storage");
    }
    verify(out.Get());
    const auto prior    = computer.ArrayTransfers();
    const auto snapshot = tree.Get();
    const auto bytes    = snapshot.Words().size_bytes();
    if (computer.ArrayTransfers().downloaded_bytes_ != prior.downloaded_bytes_ + bytes) {
        throw std::runtime_error("Incorrect explicit hierarchy transfer");
    }
    const auto      source = Geometry(67);
    const DeviceBvh plan(source);
    const auto      reference = computer.BuildBvh(plan);
    if (!std::ranges::equal(reference.Words(), snapshot.Words())) {
        throw std::runtime_error("Resident snapshot differs from ordinary build");
    }

    /*
     * Refuse cross-context access, mutation via a raw binding, a different
     * layout, and a consumer that omitted its hierarchy declaration.
     */
    const Computer other(Backend::CPU);
    Reject([&] { other.Run(tree, optimized[0], Dispatch{0, {}}); });
    const Kernel write([&] {
        const auto binding = tree.Bind();
        (void)AtomicExchange(binding, UInt(0), UInt(0));
    });
    Reject([&] { computer.Run(tree, write, Dispatch{1, {}}); });
    const Kernel missing([] { Buffer("out").Store(Tid(), Constant(0)); });
    Reject([&] { computer.Run(tree, missing, out); });
    const auto empty = computer.Build(DeviceBvh(std::span<const Triangle>{}));
    Reject([&] { computer.Run(empty, optimized[0], bindings); });
    const auto header = empty.Get();
    if (header.Words().size() != 2 || header.Words()[0] || header.Words()[1]) {
        throw std::runtime_error("Invalid empty hierarchy");
    }
    const Computer shared = computer;
    shared.Run(tree, optimized[0], bindings);
    verify(out.Get());
    std::cout << "Resident BVH " << Name(backend) << " bytes=" << bytes << " runs=" << kRuns
              << " bindings=" << end.device_bindings_ - start.device_bindings_
              << " upload=0 download=0 us/run=" << elapsed / kRuns << std::endl;
}
}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Exercise every available general-purpose resident adapter.
 * @return Nonzero on the first failure.
 */
int main() {
    using namespace XOS::Parallix;
    try {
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
