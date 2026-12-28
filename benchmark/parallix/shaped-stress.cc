/**
 * @file shaped-stress.cc
 * @brief Replay typed Warp programs and their complete vector-Jacobian products.
 */

#include "shaped.h"

#include <parallix/core/dispatch.h>
#include <parallix/core/ir/kernel.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Read an exact count of raw input or output words.
 * @param source Stream positioned at the next block.
 * @param destination Writable block.
 * @throws std::runtime_error For incomplete input.
 */
template <typename T, std::size_t Extent>
void Read(std::istream& source, std::span<T, Extent> destination) {
    if (!source.read(reinterpret_cast<char*>(destination.data()), destination.size_bytes())) {
        throw std::runtime_error("Truncated shaped reference");
    }
}

/**
 * @brief Match each reference block to the exact operation and component layout.
 * @param computer Selected general adapter.
 * @param path Reference generated on the pinned Warp CPU.
 * @throws std::runtime_error For an invalid reference or any differing result bit.
 */
void Check(const Computer& computer, const char* path) {
    std::ifstream                stream(path, std::ios::binary);
    std::array<char, 8>          magic{};
    std::array<std::uint32_t, 3> header{};
    Read(stream, std::span(magic));
    Read(stream, std::span(header));
    const auto [seed, lanes, blocks] = header;
    if (std::endian::native != std::endian::little ||
        std::string_view(magic.data(), magic.size()) != "WP1201S1" || lanes < 8 || lanes > 16384 ||
        blocks != 596) {
        throw std::runtime_error("Invalid shaped stress header");
    }
    std::size_t errors = 0, forward = 0, gradients = 0, seen = 0;
    VisitShaped(
        lanes,
        [&](const Kernel&    graph,
            std::string_view label,
            unsigned         inputs,
            unsigned         width,
            unsigned         columns) {
            std::array<std::uint32_t, 4> layout{};
            Read(stream, std::span(layout));
            if (layout[0] != label.size() || layout[1] != inputs || layout[2] != width ||
                layout[3] != columns - width) {
                throw std::runtime_error("Incorrect component count for " + std::string(label));
            }
            std::string name(label.size(), '\0');
            Read(stream, std::span(name));
            if (name != label) {
                throw std::runtime_error("Wrong shaped program order");
            }
            std::vector<std::uint32_t> table(inputs * lanes), expected(columns * lanes);
            Read(stream, std::span(table));
            Read(stream, std::span(expected));

            /*
             * An unwritten channel must fail even if its expected bit pattern
             * happens to be all zeros or all ones.
             */
            auto result = expected;
            for (auto& word : result) {
                word = ~word;
            }
            const std::array tables{std::span<const std::uint32_t>(table)};
            const std::array outputs{std::span<std::uint32_t>(result)};
            computer.Run(graph, Dispatch{lanes, {}, {}, {}, tables, outputs, {}});
            for (std::size_t i = 0; i < result.size(); ++i) {
                if (result[i] != expected[i] && ++errors <= 16) {
                    std::cerr << label << " seed " << seed << " lane " << i / columns << " column "
                              << i % columns << " Warp 0x" << std::hex << expected[i]
                              << " actual 0x" << result[i] << std::dec << '\n';
                }
            }
            ++seen;
            forward += width * lanes;
            gradients += (columns - width) * lanes;
        });
    if (seen != blocks || stream.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected shaped program count or trailing data");
    }
    const auto& device = computer.Target();
    std::cout << "PARALLIX_SHAPED_STRESS," << Name(device.backend_) << ',' << device.index_ << ','
              << seed << ',' << lanes << ',' << seen << ',' << forward << ',' << gradients << ','
              << errors << std::endl;
    if (errors) {
        throw std::runtime_error("Shaped result mismatch");
    }
}

/**
 * @brief Check shape rejection independently of device code generation.
 * @throws std::logic_error If a mismatched spatial operand is accepted.
 */
void CheckTypes() {
    const auto slopes = Computer(Backend::CPU).MapHost(std::array{2.0f}, [](Value component) {
        const auto reject = [](auto call) {
            try {
                (void)call();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted invalid spatial operands");
        };
        const auto x = Vec(3, component), a = Spatial(x, x);
        const auto h = Vec(3, Float16(1)), b = Spatial(h, h);
        reject([&] { return Spatial(x, h); });
        reject([&] { return Spatial(x, a); });
        reject([&] { return SpatialTop(Vec(6, UInt(1))); });
        reject([&] { return SpatialBottom(Mat(2, 3, Components(a))); });
        reject([&] { return SpatialDot(x, a); });
        reject([&] { return SpatialCross(a, b); });
        reject([&] { return SpatialCrossDual(a, x); });
        reject([&] { return SpatialAdjoint(Identity(3), Identity(2)); });
        reject([&] { return TransformTwist(a, a); });
        reject([&] { return TransformWrench(Pose(x, Quat(x, Constant(0))), b); });
        reject([&] { return VelocityAtPoint(a, h); });
        reject([&] { return Warp::Apply("spatial_vector", std::array{x}); });
        reject([&] { return Gradients(a, std::array{x}, b); });

        /*
         * The same input occupies both halves and all three coordinates.
         * Every occurrence must contribute to the scalar gradient.
         */
        return Grad(SpatialDot(a, Vec(6, Constant(1))), component);
    });
    if (slopes.front() != 6.0f) {
        throw std::runtime_error("Missing repeated spatial input gradient");
    }
}

/**
 * @brief Require complete agreement with Warp CPU before testing other devices.
 * @param path Path to a labelled reference file.
 * @param all Test each visible general adapter after CPU.
 * @throws std::runtime_error For an invalid sample or numerical discrepancy.
 */
void Replay(const char* path, bool all) {
    CheckTypes();
    Check(Computer(Backend::CPU), path);
    if (all) {
        for (const auto& device : Devices()) {
            if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                Check(Computer(device), path);
            }
        }
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the shaped fixture generated by the Python test driver.
 * @param argc Executable, input path and device mode.
 * @param argv Command-line arguments borrowed during the test.
 * @return Zero after exact comparison of all requested results.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[2]) != "all" && std::string_view(argv[2]) != "cpu")) {
            throw std::invalid_argument("Expected a shaped reference and cpu or all");
        }
        XOS::Parallix::Replay(argv[1], std::string_view(argv[2]) == "all");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
