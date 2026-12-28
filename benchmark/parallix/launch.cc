/**
 * @file launch.cc
 * @brief Verify logical coordinates and aggregate lengths in the presence of partial workgroups.
 */

#include <parallix/backend/directx-12/hlsl.h>
#include <parallix/backend/opencl/source.h>
#include <parallix/backend/vulkan/spirv.h>
#include <parallix/backend/webgpu/wgsl.h>
#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/task-graph.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/tile.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/nodes/tuple.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <functional>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Number of Warp columns, including the physical block size reported separately.
 */
constexpr unsigned kWidth = 15;

/**
 * @brief Compare direct and name-based unpacking in the same launch.
 * @tparam Rank Number of requested coordinates.
 * @param out Packed u32 result buffer.
 * @param start Base offset for the current output record.
 * @throws std::logic_error For an invalid scope or result arity.
 */
template <std::size_t Rank>
void Prefix(Value out, Value start) {
    const auto typed = Tid<Rank>();
    const auto named = Warp::ApplyComponents("tid", {}, Rank);
    for (unsigned j = 0; j < Rank; ++j) {
        /*
         * Reserve an impossible coordinate for disagreement. Check each
         * result independently against Warp, including incomplete prefixes.
         */
        const auto same = (typed[j] ^ named[j]) < UInt(1);
        const auto col  = Rank * (Rank - 1) / 2 + j;
        (void)AtomicExchange(out, start + UInt(col), Select(same, named[j], UInt(UINT32_MAX)));
    }
}

/**
 * @brief Record a diagnostic program using the same named len with four aggregate types.
 * @param rank Dimensionality of the launch.
 * @param count Total number of logical threads.
 * @param cooperative Request the same 64-lane block as Warp with CPU blocks enabled.
 * @return A program with one output allocation.
 * @throws std::logic_error For an invalid graph or mismatched tuple access.
 */
Kernel Program(unsigned rank, unsigned count, bool cooperative) {
    const auto body = [=] {
        const auto out = AtomicBuffer("words", count * kWidth);
        const auto i = Tid(), start = i * UInt(kWidth);
        const auto zero    = Constant(0);
        const auto q       = Quat(zero, zero, zero, Constant(1));
        const auto pose    = Pose(Vec(3, zero), q);
        const auto tile    = TileEmpty({3, 7});
        const auto members = Tuple({i, q, pose});
        const auto args    = Unpack(members);
        const auto length  = [](Value a) { return Warp::Apply("len", std::array{a}); };

        /*
         * Static projections and unpacking must preserve the two different
         * aggregate kinds and the original linear thread handle.
         */
        if (args.size() != 3 || members[0].index_ != i.index_ || args[1].index_ != q.index_ ||
            members[2].index_ != pose.index_) {
            throw std::logic_error("Tuple projection changed a member");
        }
        Prefix<1>(out, start);
        if (rank >= 2) {
            Prefix<2>(out, start);
        }
        if (rank >= 3) {
            Prefix<3>(out, start);
        }
        if (rank >= 4) {
            Prefix<4>(out, start);
        }
        const std::array lengths{
            length(args[1]), length(members[2]), length(tile), length(members)};
        for (unsigned j = 0; j < lengths.size(); ++j) {
            (void)AtomicExchange(out, start + UInt(10 + j), lengths[j]);
        }
        (void)AtomicExchange(out, start + UInt(14), Warp::Apply("block_dim", {}));
    };
    return cooperative ? Kernel(body, 64) : Kernel(body);
}

/**
 * @brief Require the static workgroup shape to match the dispatch calculation.
 * @param program Graph with a nonempty scalar store.
 * @throws std::runtime_error For malformed code or missing or repeated local sizes.
 */
void CheckGenerated(const Kernel& program) {
    const auto width = std::to_string(program.BlockSize());
    if (DirectX12::Generate(program).find("[numthreads(" + width + ", 1, 1)]") ==
            std::string::npos ||
        OpenCl::Generate(program).find("reqd_work_group_size(" + width + ", 1, 1)") ==
            std::string::npos ||
        WebGpu::Generate(program).find("@workgroup_size(" + width + ")") == std::string::npos) {
        throw std::runtime_error("Generated workgroup width mismatch");
    }

    /*
     * Decode instruction boundaries after the five-word module header.
     * OpExecutionMode with mode LocalSize has three literal dimensions.
     */
    const auto words   = Vulkan::Generate(program);
    unsigned   matches = 0;
    for (std::size_t i = 5; i < words.size();) {
        const auto count = words[i] >> 16;
        if (!count || count > words.size() - i) {
            throw std::runtime_error("Malformed SPIR-V instruction");
        }
        if ((words[i] & 0xffff) == 16 && count == 6 && words[i + 2] == 17) {
            if (words[i + 3] != program.BlockSize() || words[i + 4] != 1 || words[i + 5] != 1) {
                throw std::runtime_error("Wrong SPIR-V workgroup size");
            }
            ++matches;
        }
        i += count;
    }
    if (matches != 1) {
        throw std::runtime_error("Expected exactly one SPIR-V local size");
    }
}

/**
 * @brief Reject invalid coordinate counts, escaped tuples and missing launch axes.
 * @throws std::runtime_error For an invalid call accepted silently.
 */
void Contracts() {
    const auto reject = [](const auto& record) {
        try {
            record();
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid coordinate or tuple contract accepted");
    };
    const auto program = Kernel([&] {
        /*
         * The original scalar and the tuple containing it have different
         * lifetimes. Reject the escaped tuple even if all members survive.
         */
        const auto x = Constant(2);
        Value      escaped{};
        If(Tid() < UInt(1), [&] { escaped = Tuple({x}); });
        reject([&] { (void)Unpack(escaped); });
        reject([&] { (void)Tuple({x, escaped}); });
        reject([&] { (void)Tuple({x})[1]; });
        reject([&] { (void)Warp::ApplyComponents("tid", {}, 0); });
        reject([&] { (void)Warp::ApplyComponents("tid", {}, 5); });
        reject([&] { (void)Warp::ApplyComponents("tid", std::array{x}, 1); });
        reject([&] { ThreadCoordinates({}); });
        const auto [i, j] = Tid<2>();
        Buffer("out").Store(Tid(), Float(i + j));
    });
    reject([] { (void)Kernel([] { Buffer("a").Store(Tid(), Float(BlockDim())); }, 1025); });
    reject([] { (void)Kernel([] { Buffer("a").Store(Tid(), TileSum(Float(BlockDim()))); }, 32); });
    reject([] { (void)Kernel([] { Buffer("a").Store(Tid(), TileSum(Constant(1))); }, 1); });
    /*
     * Check generated widths independently from device availability,
     * including entries with identical instruction lists.
     */
    const auto body = [] { Buffer("a").Store(Tid(), Float(Tid())); };
    for (auto width : {1, 3, 7, 64, 127, 256, 512, 1024}) {
        const auto fixed = Kernel(body, width);
        CheckGenerated(fixed);
        if (fixed.BlockCount(0) || fixed.BlockCount(width) != 1 ||
            fixed.BlockCount(width + 1) != 2 ||
            fixed.BlockCount(UINT32_MAX) != (std::uint64_t(UINT32_MAX) + width - 1) / width) {
            throw std::runtime_error("Incorrect block count or overflow");
        }
    }
    std::array<float, 2> data{};
    const std::array     buffers{std::span<float>(data)};
    reject([&] { Validate(program, Dispatch{2, buffers}); });
}

/**
 * @brief Verify cache isolation and automatic width selection around actual exchanges.
 * @param computer Execution device sharing one cache for every width.
 * @throws std::runtime_error For an incorrect tail, fusion boundary or retained block size.
 */
void CheckBlocks(const Computer& computer) {
    /*
     * The intermediate representation is identical across these widths.
     * A stale compiled workgroup size can leave the last partial group unwritten.
     */
    const auto             body = [] { Buffer("out").Store(Tid(), Float(Tid())); };
    std::array<float, 259> result{};
    for (auto size : {3, 128, 7, 64, 3}) {
        const auto kernel = Kernel(body, size);
        result.fill(-1);
        computer.Run(kernel, {result});
        for (unsigned i = 0; i < result.size(); ++i) {
            if (result[i] != i) {
                throw std::runtime_error("Cached dispatch lost a lane");
            }
        }
    }

    /*
     * Determine the width only after the final operation has been seen.
     * The first query precedes the reduction and the second follows it.
     */
    const auto collective = Kernel([] {
        const auto input = Input("x"), out = Buffer("out");
        const auto first = BlockDim();
        const auto sum   = TileSum(input[Tid()]);
        out.Store(Tid(), sum + Float(first + BlockDim()));
    });
    if (!collective.HasCollectives() || collective.BlockSize() != 64) {
        throw std::runtime_error("Incorrect collective width");
    }
    std::array<float, 259> ones{};
    ones.fill(1);
    computer.Run(collective, {ones, result});
    for (unsigned i = 0; i < result.size(); ++i) {
        if (result[i] != (i < 256 ? 192.f : 131.f)) {
            throw std::runtime_error("Incorrect width or masked tail reduction");
        }
    }

    /*
     * Preserve explicit width when a graph fuses and keep dissimilar
     * launches separate. Each kernel must observe its own block size.
     */
    const auto add = [](int width) {
        return Kernel(
            [] {
                const auto out = Buffer("out");
                out.Store(Tid(), out[Tid()] + Float(BlockDim()));
            },
            width);
    };
    const TaskGraph mixed{add(3), add(7)};
    const TaskGraph same{add(7), add(7)};
    if (mixed.DispatchCount() != 2 || same.DispatchCount() != 1) {
        throw std::runtime_error("Incorrect width-aware graph fusion");
    }
    result.fill(0);
    computer.Run(mixed, {result});
    computer.Run(same, {result});
    if (!std::ranges::all_of(result, [](float value) { return value == 24.f; })) {
        throw std::runtime_error("Lost block width in graph replay");
    }
}

/**
 * @brief Compare raw words for a default or explicitly sized kernel.
 * @param kernel Program with one atomic output.
 * @param shape Logical launch domain.
 * @param expected Original Warp output including every padding sentinel.
 * @param label Unique launch identifier.
 * @param computer Selected execution context.
 * @param wide Restrict the two largest block sizes to the CPU suite.
 * @throws std::runtime_error For a changed value or incorrect launch configuration.
 */
void Compare(
    const Kernel&                  kernel,
    std::span<const std::uint32_t> shape,
    std::span<const std::uint32_t> expected,
    std::string_view               label,
    const Computer&                computer,
    bool                           wide = false) {
    const auto& dev = computer.Target();
    if (wide && dev.backend_ != Backend::CPU && dev.backend_ != Backend::CPU_JIT &&
        dev.backend_ != Backend::CPP_JIT_LLVM) {
        return;
    }
    const auto count = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
    std::vector<std::uint32_t> actual(expected.size(), UINT32_MAX);
    const std::array           buffers{std::span<std::uint32_t>(actual)};
    computer.Run(kernel, Dispatch{count, {}, {}, shape, {}, buffers});
    for (unsigned i = 0; i < actual.size(); ++i) {
        if (actual[i] != expected[i]) {
            std::cerr << "Launch mismatch " << Name(dev.backend_) << " domain " << label << " word "
                      << i << " got " << actual[i] << " expected " << expected[i] << '\n';
            throw std::runtime_error("Launch comparison failed");
        }
    }
    std::cout << (wide ? "PARALLIX_WIDE," : "PARALLIX_LAUNCH,") << Name(dev.backend_) << ','
              << dev.index_ << ',' << label << ',' << count << ',' << kernel.BlockSize() << ",0";
    for (auto word : actual) {
        std::cout << ',' << word;
    }
    std::cout << std::endl;
}

/**
 * @brief Check actual coordinates in both Warp CPU launch modes.
 * @param input Complete text fixture.
 * @param computers Ordered CPU-first adapter list.
 * @param cooperative Whether the reference enables cooperative blocks.
 * @throws std::runtime_error For missing lanes or mismatched observations.
 */
void Replay(std::istream& input, std::span<const Computer> computers, bool cooperative) {
    const std::array<std::vector<std::uint32_t>, 6> domains{
        {{67}, {13, 5}, {3, 1, 23}, {2, 3, 4, 5}, {1, 7, 3, 3}, {5, 4, 2, 4}}
    };
    for (unsigned id = 0; id < domains.size(); ++id) {
        const auto& shape   = domains[id];
        const auto  count   = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
        const auto  program = Program(shape.size(), count, cooperative);
        std::vector<std::uint32_t> expected(count * kWidth);
        for (auto& word : expected) {
            if (!(input >> word)) {
                throw std::runtime_error("Incomplete launch fixture");
            }
        }
        if (program.HasCollectives() || program.GroupWords() ||
            program.BlockSize() != expected[14]) {
            throw std::runtime_error("Shape-only query activated a workgroup");
        }
        const auto label = std::string(cooperative ? "block-" : "default-") + std::to_string(id);
        for (const auto& computer : computers) {
            Compare(program, shape, expected, label, computer);
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing launch data");
    }
}

/**
 * @brief Exercise the reported width as a divisor and observe both group and lane IDs.
 * @param input Original Warp output sorted by execution mode and request.
 * @param computers Ordered CPU-first adapter list.
 * @throws std::runtime_error For an invalid fixture, device result or width decision.
 */
void Widths(std::istream& input, std::span<const Computer> computers) {
    constexpr std::array kShape{259u};
    constexpr std::array kRequests{0, -7, 1, 3, 7, 16, 32, 64, 127, 128, 256, 512, 1024};
    for (bool enabled : {false, true}) {
        for (auto request : kRequests) {
            int                                      mode = 0, size = 0;
            std::array<std::uint32_t, 3 * kShape[0]> expected{};
            if (!(input >> mode >> size) || mode != enabled || size != request) {
                throw std::runtime_error("Unexpected launch width");
            }
            for (auto& word : expected) {
                if (!(input >> word)) {
                    throw std::runtime_error("Missing launch lane");
                }
            }

            /*
             * Warp ignores a valid request with CPU cooperation disabled.
             * Omit the optional width to express that policy in C++.
             */
            const auto body = [&] {
                const auto out   = AtomicBuffer("words", expected.size());
                const auto width = BlockDim(), lane = Tid(), start = lane * UInt(3);
                (void)AtomicExchange(out, start, width);
                (void)AtomicExchange(out, start + UInt(1), enabled ? TileLane() : lane % width);
                (void)AtomicExchange(out, start + UInt(2), lane / Warp::Apply("block_dim", {}));
            };
            const auto kernel = enabled ? Kernel(body, request) : Kernel(body);
            const auto label =
                std::string(enabled ? "enabled-" : "disabled-") + std::to_string(size);
            if (kernel.BlockSize() != expected[0]) {
                throw std::runtime_error("Incorrect block size");
            }
            for (const auto& computer : computers) {
                Compare(kernel, kShape, expected, label, computer, enabled && size > 256);
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing launch width data");
    }
    std::cout << "Wide checks passed\n";
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Execute the complete launch probe on selected adapters.
 * @param argc Argument count.
 * @param argv CPU or all-device mode and the reference path.
 * @return Zero for complete measurements, one on failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if ((argc != 3 && argc != 5) || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument(
                "Expected cpu or all with launch and optional block and width files");
        }
        Contracts();
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        std::ifstream file(argv[2]);
        std::ifstream blocks(
            argc == 5 ? argv[3] : "benchmark/parallix/launch-blocks-reference.txt");
        std::ifstream widths(
            argc == 5 ? argv[4] : "benchmark/parallix/launch-widths-reference.txt");
        for (const auto& computer : computers) {
            CheckBlocks(computer);
        }
        Replay(file, computers, false);
        Replay(blocks, computers, true);
        Widths(widths, computers);
        std::cout << "Launch checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
