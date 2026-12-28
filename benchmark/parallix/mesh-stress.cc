/**
 * @file mesh-stress.cc
 * @brief Compare closest-point queries on two BVH construction paths with Warp CPU.
 */

#include <parallix/core/bvh.h>
#include <parallix/core/computer.h>
#include <parallix/core/device-bvh.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/query.h>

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
        throw std::runtime_error("Truncated mesh reference");
    }
}

/**
 * @brief Record the same seven fields for either tree, without downloading device nodes.
 * @param lanes Number of independent queries.
 * @param device Bind the output of a device build when present.
 * @return One query per thread.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel Probe(unsigned lanes, const DeviceBvh* device) {
    return Kernel([&] {
        const auto       tree  = device ? device->Bind() : Table("mesh");
        const auto       input = Input("queries"), output = AtomicBuffer("result", lanes * 7);
        const auto       base = Tid() * UInt(4);
        const Vector3    point{input[base], input[base + UInt(1)], input[base + UInt(2)]};
        const auto       limit = input[base + UInt(3)];
        const auto       hit   = MeshQueryPointNoSign(tree, point, limit);
        const auto       p     = MeshEvalPosition(tree, hit.face_, hit.u_, hit.v_);
        const std::array fields{
            Float(hit.face_ + UInt(1)), hit.u_, hit.v_, p.x_, p.y_, p.z_, Length(p - point)};
        for (unsigned field = 0; field < fields.size(); ++field) {
            const auto miss = field == 6 ? limit : Constant(0);
            (void)AtomicExchange(
                output,
                Tid() * UInt(7) + UInt(field),
                AsUInt(Select(hit.hit_, fields[field], miss)));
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
    static_assert(sizeof(Triangle) == 9 * sizeof(float));
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 3> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, faces] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WP1201Q1" || lanes < 8 ||
        lanes > 1000000 || faces != 64) {
        throw std::runtime_error("Invalid mesh stress header");
    }
    std::vector<Triangle>      triangles(faces);
    std::vector<float>         queries(4 * lanes);
    std::vector<std::uint32_t> result(7 * lanes);
    std::vector<std::uint32_t> expected(result.size());
    Read(stream, std::span(triangles));
    Read(stream, std::span(queries));
    Read(stream, std::span(expected));
    if (stream.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected trailing mesh data");
    }

    const Bvh        host(triangles);
    const DeviceBvh  device(triangles);
    const auto       plain = Probe(lanes, nullptr), fused = Probe(lanes, &device);
    const std::array tables{host.Words()};
    const std::array views{View(queries)};
    const std::array outputs{std::span(result)};
    const auto       verify = [&](const Computer& computer) {
        const auto& target = computer.Target();
        for (bool build : {false, true}) {
            for (std::size_t i = 0; i < result.size(); ++i) {
                result[i] = ~expected[i];
            }
            if (build) {
                computer.Run(device, fused, Dispatch{lanes, {}, {}, {}, {}, outputs, views});
            } else {
                computer.Run(plain, Dispatch{lanes, {}, {}, {}, tables, outputs, views});
            }
            unsigned errors = 0;
            for (std::size_t i = 0; i < result.size(); ++i) {
                const auto bits = result[i];
                if (bits != expected[i] && ++errors <= 12) {
                    std::cerr << "Mesh seed " << seed << " lane " << i / 7 << " field " << i % 7
                              << " Warp 0x" << std::hex << expected[i] << " actual 0x" << bits
                              << std::dec << '\n';
                }
            }
            std::cout << "PARALLIX_MESH_STRESS," << Name(target.backend_) << ',' << target.index_
                      << ',' << (build ? "device" : "host") << ',' << seed << ',' << lanes << ','
                      << result.size() << ',' << errors << std::endl;
            if (errors) {
                throw std::runtime_error("Closest point mismatch");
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
 * @brief Run the mesh fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a mesh reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
