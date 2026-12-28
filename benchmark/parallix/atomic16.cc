/**
 * @file atomic16.cc
 * @brief Compare narrow atomic updates and their input adjoints against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>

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
 * @brief Five independent partner patterns for each destination encoding.
 */
constexpr unsigned kLanes = 5 * 65536;

/**
 * @brief Compare one update per destination. Only this lane reads the final slot.
 * @param type Floating format occupying the low half of each word.
 * @param op Operation allowed for this type in Warp.
 * @param options Shared graph compilation policy.
 * @return Program emitting the previous payload and the operand derivative.
 * @throws std::logic_error For invalid graph operands.
 */
Kernel Program(ScalarType type, AtomicOp op, KernelOptions options) {
    return Kernel(
        [=] {
            const auto cells   = AtomicBuffer("cells", kLanes, type);
            const auto result  = AtomicBuffer("result", kLanes * 2);
            const auto data    = Array(Table("input"), {kLanes, 2}, type);
            const auto lane    = Tid();
            const auto operand = At(data, {lane, UInt(0)});
            const auto seed    = At(data, {lane, UInt(1)});
            const auto old     = AtomicUpdate(op, cells, std::array{lane}, operand);
            const auto slope   = AtomicGrad(op, cells, lane, operand, seed);

            /*
             * Adjacent slots make an omitted output visible without allowing
             * either value to overwrite the forward destination.
             */
            (void)AtomicExchange(result, lane * UInt(2), Bits16(old));
            (void)AtomicExchange(result, lane * UInt(2) + UInt(1), Bits16(slope));
        },
        options);
}

/**
 * @brief Independently assemble the same program from explicit graph instructions.
 * @param type Narrow floating format.
 * @param name Warp operation suffix.
 * @param options Shared graph compilation policy.
 * @return Executable graph containing both the update and its input adjoint.
 */
Kernel Direct(ScalarType type, std::string_view name, KernelOptions options) {
    IR::Builder g;
    const auto  cells   = g.AtomicBuffer("cells", {kLanes}, type);
    const auto  result  = g.AtomicBuffer("result", kLanes * 2);
    const auto  data    = g.Array(g.Add({Op::TABLE, {}, "input"}), {kLanes, 2}, type);
    const auto  lane    = g.Add({Op::TID});
    const auto  operand = g.Add({
        Op::LOAD, {data, lane, g.UInt(0)}
    });
    const auto  seed    = g.Add({
        Op::LOAD, {data, lane, g.UInt(1)}
    });
    const auto  old     = g.Call("atomic_" + std::string(name), {cells, lane, operand});
    const auto  slope   = g.Call("atomic_grad_" + std::string(name), {cells, lane, operand, seed});
    const auto  first   = g.Add({
        Op::MUL, {lane, g.UInt(2)}
    });
    g.Call("atomic_exch", {result, first, g.Word(type, old)});
    const auto base   = g.Add({
        Op::MUL, {lane, g.UInt(2)}
    });
    const auto second = g.Add({
        Op::ADD, {base, g.UInt(1)}
    });
    g.Call("atomic_exch", {result, second, g.Word(type, slope)});
    return g.Compile(options);
}

/**
 * @brief Force competing updates and check the multiset of old values at every destination.
 * @param computer Selected execution device.
 * @param type FP16 or BF16.
 * @throws std::runtime_error If an update is lost or the high half of a word changes.
 */
void Contend(const Computer& computer, ScalarType type) {
    /*
     * All sums are small exact integers. Consecutive lanes compete for
     * the same destination, crossing workgroup boundaries at most slots.
     */
    constexpr unsigned         kCells = 257, kWriters = 71;
    const auto                 kernel = Kernel([=] {
        const auto cells = AtomicBuffer("cells", kCells, type);
        const auto out   = AtomicBuffer("old", kCells * kWriters);
        const auto one   = type == ScalarType::F16 ? Float16(1.0f) : BFloat16(1.0f);
        const auto old   = AtomicAdd(cells, Tid() / UInt(kWriters), one);
        (void)AtomicExchange(out, Tid(), ToUInt(Float(old)));
    });
    std::vector<std::uint32_t> cells(kCells, 0xabcd0000u), old(kCells * kWriters, UINT32_MAX);
    const std::array<std::span<std::uint32_t>, 2> buffers{cells, old};
    computer.Run(kernel, Dispatch{kCells * kWriters, {}, {}, {}, {}, buffers});
    for (unsigned j = 0; j < kCells; ++j) {
        /*
         * Atomic execution order may vary. Each prefix must still occur exactly once.
         */
        auto row = std::span(old).subspan(j * kWriters, kWriters);
        std::ranges::sort(row);
        const auto expected = type == ScalarType::F16 ? 0xabcd5470u : 0xabcd428eu;
        if (cells[j] != expected) {
            throw std::runtime_error("Incorrect narrow atomic sum or padding");
        }
        for (unsigned i = 0; i < kWriters; ++i) {
            if (row[i] != i) {
                throw std::runtime_error("Incorrect narrow atomic old value");
            }
        }
    }
}

/**
 * @brief Replay the pinned order of CPU operations and preserve diagnostic counts.
 * @param path Little-endian oracle produced by atomic16-reference.py.
 * @param devices Active execution contexts in CPU-first order.
 * @return True only when all raw results and gradients match.
 * @throws std::runtime_error For malformed or truncated reference records.
 */
bool Replay(const char* path, const std::vector<Computer>& devices) {
    /*
     * One header followed by six columns of raw unsigned 16-bit payloads.
     */
    std::ifstream                input(path, std::ios::binary);
    std::array<std::uint32_t, 3> header{};
    if (std::endian::native != std::endian::little ||
        !input.read(reinterpret_cast<char*>(header.data()), sizeof(header)) ||
        header[0] != 0x36314150u || header[2] != kLanes) {
        throw std::runtime_error("Invalid narrow atomic fixture");
    }
    constexpr std::array kOps{AtomicOp::ADD, AtomicOp::SUB, AtomicOp::MIN, AtomicOp::MAX};
    constexpr std::array kNames{"add", "sub", "min", "max"};
    bool                 passed = true;
    for (auto type : {ScalarType::F16, ScalarType::BF16}) {
        const bool half = type == ScalarType::F16;
        for (const auto& computer : devices) {
            Contend(computer, type);
        }
        for (unsigned op = 0; op < (half ? 2u : 4u); ++op) {
            /*
             * Inputs consist of initial storage, contribution and seed. Use a
             * different high half in every slot to detect word-wide overwrites.
             */
            std::vector<std::array<std::uint16_t, 6>> rows(kLanes);
            if (!input.read(reinterpret_cast<char*>(rows.data()), kLanes * 12)) {
                throw std::runtime_error("Truncated narrow atomic fixture");
            }
            std::vector<std::uint32_t> initial(kLanes), data(kLanes * 2);
            for (unsigned i = 0; i < kLanes; ++i) {
                initial[i]      = rows[i][0] | ((i ^ 0xabcd) << 16);
                data[2 * i]     = rows[i][1];
                data[2 * i + 1] = rows[i][2];
            }
            const std::array<std::span<const std::uint32_t>, 1> tables{data};
            for (const bool optimize : {true, false}) {
                const KernelOptions options{.optimize_ = optimize};
                const auto          typed  = Program(type, kOps[op], options);
                const auto          direct = Direct(type, kNames[op], options);
                if (!std::ranges::equal(typed.Nodes(), direct.Nodes()) ||
                    !std::ranges::equal(typed.Atomics(), direct.Atomics()) ||
                    !std::ranges::equal(typed.AtomicLengths(), direct.AtomicLengths()) ||
                    !std::ranges::equal(typed.Tables(), direct.Tables())) {
                    throw std::runtime_error("Atomic16 frontend mismatch");
                }
                for (const auto* kernel : {&typed, &direct}) {
                    for (const auto& computer : devices) {
                        const auto&                device = computer.Target();
                        auto                       cells  = initial;
                        std::vector<std::uint32_t> result(2 * kLanes, UINT32_MAX);
                        const std::array<std::span<std::uint32_t>, 2> buffers{cells, result};
                        computer.Run(*kernel, Dispatch{kLanes, {}, {}, {}, tables, buffers});

                        /*
                         * Count old, updated and reverse words separately. Include
                         * padding failures in the corresponding updated-word count.
                         */
                        std::array<unsigned, 3> errors{};
                        for (unsigned i = 0; i < kLanes; ++i) {
                            const std::array actual{result[2 * i], cells[i], result[2 * i + 1]};
                            for (unsigned j = 0; j < 3; ++j) {
                                const auto expected =
                                    rows[i][j + 3] | (j == 1 ? initial[i] & 0xffff0000u : 0u);
                                if (actual[j] != expected) {
                                    passed = false;
                                    if (errors[j]++ < 3) {
                                        std::cerr << "Atomic16 mismatch " << Name(device.backend_)
                                                  << ' ' << (half ? "f16" : "bf16") << ' '
                                                  << kNames[op] << " lane " << i << " column " << j
                                                  << " inputs " << std::hex << rows[i][0] << ' '
                                                  << rows[i][1] << ' ' << rows[i][2] << " Warp "
                                                  << expected << " device " << actual[j] << std::dec
                                                  << '\n';
                                    }
                                }
                            }
                        }
                        const auto prefix =
                            kernel == &direct
                                ? (optimize ? "PARALLIX_IR_ATOMIC16," : "PARALLIX_RAW_IR_ATOMIC16,")
                                : (optimize ? "PARALLIX_ATOMIC16," : "PARALLIX_RAW_ATOMIC16,");
                        std::cout << prefix << Name(device.backend_) << ',' << device.index_ << ','
                                  << (half ? "f16" : "bf16") << ',' << kNames[op] << ','
                                  << header[1] << ',' << kLanes << ',' << errors[0] << ','
                                  << errors[1] << ',' << errors[2] << '\n';
                    }
                }
            }
        }
    }
    if (input.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing narrow atomic data");
    }
    return passed;
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Replay FP16 and BF16 atomics on the requested devices.
 * @param argc Command-line length.
 * @param argv Optional mode and fixture path.
 * @return Zero only when all selected devices match exactly.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc != 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and a fixture path");
        }
        std::vector<Computer> computers;
        computers.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    computers.emplace_back(device);
                }
            }
        }
        if (!Replay(argv[2], computers)) {
            throw std::runtime_error("Atomic16 comparison failed");
        }
        std::cout << "Atomic16 checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
