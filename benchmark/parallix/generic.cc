/**
 * @file generic.cc
 * @brief Compare shaped integer operations, rounding and classification with Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Collect full words for each component, preserving the original matrix shape.
 * @param id Program index selecting integer representation and shape.
 * @param data Table containing two bit patterns, a safe left operand and shift counts.
 * @param words Destination columns of this lane in reference order.
 * @throws std::logic_error For mismatched operands, ranks or an invalid scope.
 */
void Bits(unsigned id, Value data, std::vector<Value>& words) {
    /*
     * The six-element case is a rectangular matrix. A vector of the same
     * length must never satisfy a matrix operation in a subsequent call.
     */
    constexpr std::array kWidths{1u, 5u, 6u};
    constexpr std::array kExtra{
        IntegerType::I8,
        IntegerType::U8,
        IntegerType::I16,
        IntegerType::U16,
        IntegerType::I64,
        IntegerType::U64};
    const auto     width   = id < 6 ? kWidths[id % 3] : 6u;
    const auto     type    = id < 3 ? IntegerType::I32 : id < 6 ? IntegerType::U32 : kExtra[id - 6];
    const bool     wide    = type == IntegerType::I64 || type == IntegerType::U64;
    const unsigned stride  = wide ? 2u : 1u;
    const auto     start   = Tid() * UInt(4 * width * stride);
    const auto     operand = [&](unsigned group) {
        /*
         * Gather one complete operand before choosing its scalar or
         * aggregate representation. Keep the physical table row-major.
         */
        std::vector<Value> items;
        for (unsigned j = 0; j < width; ++j) {
            /*
             * Preserve both raw halves of a wide input, including its sign.
             */
            const auto address = start + UInt((group * width + j) * stride);
            const auto low     = ReadWord(data, address);
            items.push_back(
                wide ? Integer(type, low, ReadWord(data, address + UInt(1))) : Integer(type, low));
        }
        if (width == 1) {
            return items.front();
        }
        return width == 5 ? Vec(items) : Mat(2, 3, items);
    };

    /*
     * Only left shift uses the bounded base. Signed right shift must
     * observe both signs of the unrestricted first operand.
     */
    const auto x = operand(0), y = operand(1), base = operand(2), count = operand(3);
    const auto apply = [&](std::string_view name, std::initializer_list<Value> args) {
        const auto value = Warp::Apply(name, args);
        if (width == 1) {
            words.push_back(LowWord(value));
            return;
        }

        /*
         * Check rank before flattening. A lost axis would leave all of the
         * individual result words unchanged and escape a numerical check.
         */
        if (width == 6) {
            (void)Extent(value, 1);
        }
        for (auto item : Components(value)) {
            words.push_back(LowWord(item));
            if (wide) {
                words.push_back(HighWord(item));
            }
        }
    };
    apply("bit_and", {x, y});
    apply("bit_or", {x, y});
    apply("bit_xor", {x, y});
    apply("invert", {x});
    apply("lshift", {base, count});
    apply("rshift", {x, count});

    /*
     * Population count returns an i32 scalar. Remainder has a vector
     * overload but no corresponding matrix registration.
     */
    if (width == 1) {
        apply("bit_count", {x});
    } else if (width == 5) {
        apply("mod", {x, y});
    }
}

/**
 * @brief Build one program with exact input and result word counts.
 * @param id Program number from zero through thirteen.
 * @param lanes Number of independent inputs including any incomplete workgroup.
 * @param columns Required result words per thread.
 * @return Kernel taking one read-only table and one u32 output.
 * @throws std::logic_error For invalid operands or an unexpected number of results.
 */
Kernel Program(unsigned id, unsigned lanes, unsigned columns) {
    return Kernel([=] {
        /*
         * The first twelve programs exercise integer shapes. Keep the
         * rounding inputs separate from the exceptional floating values.
         */
        const auto         data = Table("samples"), output = AtomicBuffer("words", lanes * columns);
        std::vector<Value> words;
        if (id < 12) {
            Bits(id, data, words);
        } else if (id == 12) {
            /*
             * Preserve both signs of zero and the encodings on either side
             * of a tie. Record every result without widening it.
             */
            const auto start = Tid() * UInt(2);
            const auto x     = AsFloat(ReadWord(data, start));
            const auto y     = AsFloat(ReadWord(data, start + UInt(1)));
            for (auto name :
                 {"ceil", "floor", "frac", "rint", "round", "trunc", "nonzero", "sign", "step"}) {
                words.push_back(AsUInt(Warp::Apply(name, std::array{x})));
            }
            words.push_back(AsUInt(Warp::Apply("floordiv", std::array{x, y})));
        } else {
            /*
             * Each larger aggregate includes a different prefix of the
             * same raw encodings so a misplaced reduction is observable.
             */
            const auto           start = Tid() * UInt(6);
            std::array<Value, 6> items;
            for (unsigned i = 0; i < items.size(); ++i) {
                items[i] = AsFloat(ReadWord(data, start + UInt(i)));
            }
            const auto classify = [&](Value x) {
                for (auto name : {"isfinite", "isinf", "isnan"}) {
                    words.push_back(Select(Warp::Apply(name, std::array{x}), UInt(1), UInt(0)));
                }
            };
            classify(items[0]);
            classify(Vec(std::span(items).first<5>()));
            classify(Quat(items[0], items[1], items[2], items[3]));
            classify(Mat(2, 3, items));
            words.push_back(
                Select(Warp::Apply("unot", std::array{Tid() < UInt(31)}), UInt(1), UInt(0)));
        }

        /*
         * Keep a disjoint physical slot for every result. The host reads
         * the buffer once after the entire kernel has finished.
         */
        if (words.size() != columns) {
            throw std::logic_error("Wrong generic result width");
        }
        const auto out = Tid() * UInt(columns);
        for (unsigned j = 0; j < columns; ++j) {
            (void)AtomicExchange(output, out + UInt(j), words[j]);
        }
    });
}

/**
 * @brief Enforce shape and component type rules independently of the external fixture.
 * @throws std::runtime_error If an invalid operation records successfully.
 */
void Contracts() {
    (void)Kernel([] {
        /*
         * Keep element count unchanged when varying rank or orientation.
         * A vector-only remainder must remain invalid for matrices.
         */
        const auto x = Integer(IntegerType::I32, 3), y = UInt(1), f = Constant(1);
        const auto m        = Mat({
            {x, x},
            {x, x},
            {x, x}
        });
        const auto other    = Mat({
            {y, y},
            {y, y},
            {y, y}
        });
        const auto floating = Mat({
            {f, f}
        });
        const auto reject   = [](const auto& operation) {
            try {
                (void)operation();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Accepted an invalid matrix operation");
        };
        reject([&] {
            return Mat({
                {x, y}
            });
        });
        reject([&] { return m & Transpose(m); });
        reject([&] { return m ^ Vec(6, x); });
        reject([&] { return m | other; });
        reject([&] { return m << x; });
        reject([&] { return m % m; });
        reject([&] { return floating >> floating; });
        reject([&] { return ~floating; });

        /*
         * A single column retains its matrix axis after complementation.
         */
        const auto column = Mat({{x}, {x}});
        Buffer("out").Store(Tid(), Float(Extent(~column ^ column, 1)));
    });
}

/**
 * @brief Check full words on every selected adapter before printing a complete result.
 * @param input Interleaved input and output columns from Warp CPU.
 * @param computers Borrowed CPU-first list of devices.
 * @param lanes Independent rows per program.
 * @throws std::runtime_error For invalid input, dispatch failures or any unequal bit.
 */
void Replay(std::istream& input, std::span<const Computer> computers, unsigned lanes) {
    /*
     * Matrix programs omit remainder. Scalar programs include population
     * counts. Classification returns booleans in individual u32 slots.
     */
    constexpr std::array kInputs{4u, 20u, 24u, 4u, 20u, 24u, 24u, 24u, 24u, 24u, 48u, 48u, 2u, 6u};
    constexpr std::array kOutputs{
        7u, 35u, 36u, 7u, 35u, 36u, 36u, 36u, 36u, 36u, 72u, 72u, 10u, 13u};
    for (unsigned id = 0; id < kInputs.size(); ++id) {
        /*
         * Split complete input rows from their oracle columns before
         * binding only the operands as a read-only table.
         */
        const auto                 program = Program(id, lanes, kOutputs[id]);
        std::vector<std::uint32_t> data(lanes * kInputs[id]), expected(lanes * kOutputs[id]);
        for (unsigned lane = 0; lane < lanes; ++lane) {
            for (unsigned j = 0; j < kInputs[id]; ++j) {
                input >> data[lane * kInputs[id] + j];
            }
            for (unsigned j = 0; j < kOutputs[id]; ++j) {
                input >> expected[lane * kOutputs[id] + j];
            }
            if (!input) {
                throw std::runtime_error("Incomplete generic input");
            }
        }

        /*
         * Initialize output words to their complements so a missing store
         * cannot accidentally match an expected zero or an all-ones mask.
         */
        const std::array tables{std::span<const std::uint32_t>(data)};
        for (const auto& computer : computers) {
            const auto&                dev = computer.Target();
            std::vector<std::uint32_t> actual(expected.size());
            std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
            const std::array buffers{std::span<std::uint32_t>(actual)};
            computer.Run(program, Dispatch{lanes, {}, {}, {}, tables, buffers});

            /*
             * Stop at the first differing bit pattern and preserve its
             * program, lane and column for direct reproduction.
             */
            for (unsigned j = 0; j < actual.size(); ++j) {
                if (actual[j] != expected[j]) {
                    std::cerr << "Generic mismatch " << Name(dev.backend_) << " program " << id
                              << " lane " << j / kOutputs[id] << " column " << j % kOutputs[id]
                              << " got " << actual[j] << " expected " << expected[j] << '\n';
                    throw std::runtime_error("Generic comparison failed");
                }
            }
            std::cout << "PARALLIX_GENERIC," << Name(dev.backend_) << ',' << dev.index_ << ',' << id
                      << ',' << lanes;
            for (auto word : actual) {
                std::cout << ',' << word;
            }
            std::cout << '\n';
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing generic data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Compare generic calls on the CPU or every available general compute adapter.
 * @param argc Argument count.
 * @param argv Mode, text fixture and optional lane count.
 * @return Zero for complete measurements or one on failure.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        /*
         * Limit stress fixtures to the range supported by the generator.
         */
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if ((argc != 3 && argc != 4) || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument(
                "Expected cpu or all, generic reference and optional lanes");
        }
        unsigned lanes = 131;
        if (argc == 4) {
            const std::string_view text   = argv[3];
            const auto             end    = text.data() + text.size();
            const auto             parsed = std::from_chars(text.data(), end, lanes);
            if (parsed.ec != std::errc{} || parsed.ptr != end || lanes < 49 || lanes > 65536) {
                throw std::invalid_argument("Invalid generic lane count");
            }
        }
        Contracts();

        /*
         * Compare the reference CPU first. Include every enumerated general
         * adapter without substituting the CPU for missing devices.
         */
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
        Replay(file, computers, lanes);
        std::cout << "Generic checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
