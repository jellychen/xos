/**
 * @file ray-stress.cc
 * @brief Compare ray queries and mesh derivatives on two BVH construction paths with Warp CPU.
 */

#include <parallix/core/bvh.h>
#include <parallix/core/computer.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/query.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Read a complete little-endian block.
 * @param source Input file.
 * @param destination Bounded destination of the requested element type.
 * @throws std::runtime_error For incomplete input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> destination) {
    if (!source.read(reinterpret_cast<char*>(destination.data()), destination.size_bytes())) {
        throw std::runtime_error("Truncated ray reference");
    }
}

/**
 * @brief Check the legacy output parameters with distinct nonzero miss defaults.
 * @param tree Bound mesh hierarchy.
 * @param p Ray origin.
 * @param d Ray direction.
 * @param bound Exclusive ray parameter limit.
 * @return A hit snapshot with miss residuals in place of zero fields.
 * @throws std::logic_error For invalid graph operations.
 */
RayHit TraceInto(Value tree, const Vector3& p, const Vector3& d, Value bound) {
    auto    t = Constant(1), u = Constant(2), v = Constant(3), sign = Constant(4), face = UInt(7);
    Vector3 normal{Constant(5), Constant(6), Constant(7)};
    const auto hit      = MeshQueryRay(tree, p, d, bound, t, u, v, sign, normal, face);
    const auto residual = [&](Value x, float initial) { return Select(hit, x, x - initial); };
    return {
        hit,
        Select(hit, face, face - UInt(7)),
        residual(t, 1),
        residual(u, 2),
        residual(v, 3),
        {residual(normal.x_, 5), residual(normal.y_, 6), residual(normal.z_, 7)},
        residual(sign, 4)
    };
}

/**
 * @brief Query one ray and check independent position and velocity gradients.
 * @param lanes Number of threads with twelve input words each.
 * @param device Bind an on-device hierarchy when present.
 * @return The same graph for either hierarchy construction path.
 * @throws std::logic_error For invalid graph operations or missing adjoints.
 */
Kernel Probe(unsigned lanes, const DeviceBvh* device) {
    return Kernel([&] {
        /*
         * The first three output seeds weight t, u and v. Reuse them in
         * two independent interpolation pullbacks over unconstrained UVs.
         */
        const auto    tree = device ? device->Bind() : Table("mesh");
        const auto    src  = Input("rays");
        const auto    out  = AtomicBuffer("result", lanes * 39);
        const auto    base = Tid() * UInt(12);
        const auto    read = [&](unsigned j) { return src[base + UInt(j)]; };
        const Vector3 p{read(0), read(1), read(2)}, d{read(3), read(4), read(5)};
        const auto    bound = read(6), seed = Vec({read(7), read(8), read(9)});
        const auto    u = read(10), v = read(11);
        const auto    hit = device ? TraceInto(tree, p, d, bound) : MeshQueryRay(tree, p, d, bound);
        const auto    inputs = std::array{Vec({p.x_, p.y_, p.z_}), Vec({d.x_, d.y_, d.z_}), bound};
        const auto    gradients = Gradients(Vec({hit.t_, hit.u_, hit.v_}), inputs, seed);

        /*
         * Check both corner and direct vertex addressing. The corner
         * stream deliberately repeats vertices along the shared edge.
         */
        const auto corner = Tid() % UInt(48), face = corner / UInt(3);
        const auto index  = MeshGetIndex(tree, corner);
        const auto normal = MeshEvalFaceNormal(tree, face);
        const auto point = MeshGetPoint(tree, corner), speed = MeshGetVelocity(tree, corner);
        const auto vertex = MeshGet(tree).Point(Tid() % UInt(32));
        const auto pos    = MeshEvalPosition(tree, face, u, v),
                   vel    = MeshEvalVelocity(tree, face, u, v);
        const auto duv    = [&](const Vector3& value) {
            return Gradients(Vec({value.x_, value.y_, value.z_}), std::array{u, v}, seed);
        };
        const auto                  dp = duv(pos), dv = duv(vel);
        const auto                  zero = Constant(0);
        const std::array<Value, 39> fields{
            Select(hit.hit_, Constant(1), zero),
            device ? Float(hit.face_) : Select(hit.hit_, Float(hit.face_), zero),
            hit.sign_,
            hit.normal_.x_,
            hit.normal_.y_,
            hit.normal_.z_,
            device ? hit.t_ : Select(hit.hit_, hit.t_, zero),
            hit.u_,
            hit.v_,
            gradients[0][0],
            gradients[0][1],
            gradients[0][2],
            gradients[1][0],
            gradients[1][1],
            gradients[1][2],
            gradients[2],
            Float(index),
            normal.x_,
            normal.y_,
            normal.z_,
            point.x_,
            point.y_,
            point.z_,
            speed.x_,
            speed.y_,
            speed.z_,
            vertex.x_,
            vertex.y_,
            vertex.z_,
            pos.x_,
            pos.y_,
            pos.z_,
            vel.x_,
            vel.y_,
            vel.z_,
            dp[0],
            dp[1],
            dv[0],
            dv[1]};
        for (unsigned j = 0; j < fields.size(); ++j) {
            (void)AtomicExchange(out, Tid() * UInt(39) + UInt(j), AsUInt(fields[j]));
        }
    });
}

/**
 * @brief Test both host and device construction on each selected adapter.
 * @param path Mesh fixture produced by the pinned Warp CPU package.
 * @param all Test all general adapters after CPU verification.
 * @throws std::runtime_error For malformed data or any mismatched result bit.
 */
void Replay(const char* path, bool all) {
    static_assert(sizeof(Point3) == 3 * sizeof(float));
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 2> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WP1201R1" || lanes < 48 ||
        lanes > 1000000) {
        throw std::runtime_error("Invalid ray stress header");
    }
    std::array<Point3, 32>        positions{}, speeds{};
    std::array<std::uint32_t, 48> indices{};
    std::vector<float>            queries(12 * lanes);
    std::vector<std::uint32_t>    expected(39 * lanes);

    /*
     * Bound each output allocation to 30 MiB. A multiple of 48 and 32
     * preserves both corner and vertex addressing across dispatches.
     */
    constexpr unsigned         kBatch   = 196608;
    const auto                 capacity = std::min(lanes, kBatch);
    std::vector<std::uint32_t> result(39 * capacity);
    Read(stream, std::span(positions));
    Read(stream, std::span(speeds));
    Read(stream, std::span(indices));
    for (auto index : indices) {
        if (index >= positions.size()) {
            throw std::runtime_error("Invalid ray mesh index");
        }
    }
    Read(stream, std::span(queries));
    Read(stream, std::span(expected));
    if (stream.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected trailing ray data");
    }

    auto             vertices   = std::bit_cast<std::array<float, 96>>(positions);
    auto             velocities = std::bit_cast<std::array<float, 96>>(speeds);
    const Bvh        host(positions, indices, speeds);
    const DeviceBvh  device(View(vertices, {32, 3}), indices, View(velocities, {32, 3}));
    const auto       plain = Probe(capacity, nullptr), fused = Probe(capacity, &device);
    const std::array tables{host.Words()};
    const std::array outputs{std::span(result)};
    const auto       verify = [&](const Computer& computer) {
        const auto& target = computer.Target();
        for (bool build : {false, true}) {
            /*
             * Preserve the first mismatch per field across all dispatches.
             * Complement each expected word so an unwritten slot also fails.
             */
            std::array<unsigned, 39> failures{};
            unsigned                 errors = 0;
            for (unsigned offset = 0; offset < lanes; offset += capacity) {
                const auto       count     = std::min(lanes - offset, capacity);
                const auto       reference = std::span(expected).subspan(39 * offset, 39 * count);
                const std::array views{View(std::span(queries).subspan(12 * offset, 12 * count))};
                for (std::size_t i = 0; i < reference.size(); ++i) {
                    result[i] = ~reference[i];
                }
                if (build) {
                    computer.Run(device, fused, Dispatch{count, {}, {}, {}, {}, outputs, views});
                } else {
                    computer.Run(plain, Dispatch{count, {}, {}, {}, tables, outputs, views});
                }
                for (std::size_t i = 0; i < reference.size(); ++i) {
                    const auto bits = result[i];
                    if (bits != reference[i]) {
                        ++errors;
                        if (++failures[i % 39] > 1) {
                            continue;
                        }
                        std::cerr << "Ray seed " << seed << " lane " << offset + i / 39 << " field "
                                  << i % 39 << " Warp 0x" << std::hex << reference[i]
                                  << " actual 0x" << bits << std::dec << '\n';
                    }
                }
            }
            if (lanes == 4097) {
                for (unsigned lane = 0; lane < lanes; ++lane) {
                    std::cout << "PARALLIX_RAY_WORDS," << lane;
                    for (unsigned j = 0; j < 39; ++j) {
                        std::cout << ',' << result[lane * 39 + j];
                    }
                    std::cout << '\n';
                }
            }
            std::cout << "PARALLIX_RAY_STRESS," << Name(target.backend_) << ',' << target.index_
                      << ',' << (build ? "device-output" : "host-result") << ',' << seed << ','
                      << lanes << ',' << expected.size() << ',' << errors << std::endl;
            if (errors) {
                throw std::runtime_error("Ray mismatch");
            }
        }
    };
    verify(Computer(Backend::CPU));
    if (all) {
        for (const auto& target : Devices()) {
            if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_)) {
                verify(Computer(target));
            }
        }
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the ray fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a ray reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
