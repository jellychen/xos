/**
 * @file search.cc
 * @brief Replay typed Warp CPU array searches with raw device words.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/task-graph.h>
#include <parallix/core/nodes/array.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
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
 * @brief Concrete key types in the Warp registration order.
 */
constexpr std::array kTypes{
    ScalarType::BF16,
    ScalarType::F16,
    ScalarType::F32,
    ScalarType::F64,
    ScalarType::I16,
    ScalarType::I32,
    ScalarType::I64,
    ScalarType::I8,
    ScalarType::U16,
    ScalarType::U32,
    ScalarType::U64,
    ScalarType::U8};

/**
 * @brief Labels used by the independent Python fixture.
 */
constexpr std::array kNames{
    "bfloat16",
    "float16",
    "float32",
    "float64",
    "int16",
    "int32",
    "int64",
    "int8",
    "uint16",
    "uint32",
    "uint64",
    "uint8"};

/**
 * @brief Construct one device program without transferring intermediate search results.
 * @param type Key and element format.
 * @param count Number of elements in the shared sorted table.
 * @param lanes Number of probes in the fixture.
 * @param width Four indices and three copied scalars in words.
 * @return A kernel for the full, bounded and private-array searches.
 * @throws std::logic_error For invalid graph bindings or unsupported operators.
 */
Kernel Program(ScalarType type, int count, int lanes, unsigned width) {
    return Kernel([=] {
        /*
         * A single table carries all keys. Neither unsigned machine indices nor
         * signed Warp bounds pass through a floating-point conversion.
         */
        const auto xs     = Array(Table("values"), {count}, type);
        const auto keys   = Array(Table("keys"), {lanes}, type);
        const auto bounds = Array(Table("bounds"), {lanes, 2}, ScalarType::I32);
        const auto out    = AtomicBuffer("out", lanes * width);
        const auto lane = Tid(), key = keys[lane];
        const auto full   = LowerBound(xs, key);
        const auto begin  = At(bounds, {lane, UInt(0)});
        const auto end    = At(bounds, {lane, UInt(1)});
        const auto part   = Warp::Apply("lower_bound", std::array{xs, begin, end, key});
        const auto length = Warp::Apply("len", std::array{xs});

        /*
         * Initialize every entry before searching the lane's moving window.
         * A second private array tests dynamic addressing and zero fill.
         */
        const auto start = lane % (length - UInt(6));
        const auto local = Empty({7}, type);
        ForRange(UInt(7), [&](Value j) { local.Store(j, xs[start + j]); });
        const auto slot   = LowerBound(local, key);
        const auto zeros  = Zeros({2, 3}, type);
        const auto column = lane % UInt(3);
        SetAt(zeros, {UInt(1), column}, key);

        /*
         * Each thread owns a distinct row including the possibly unaligned
         * low/high pairs that follow its four integer result columns.
         */
        const auto       base = lane * UInt(width);
        const std::array positions{full, part, slot, length};
        for (unsigned j = 0; j < positions.size(); ++j) {
            (void)AtomicExchange(out, base + UInt(j), positions[j]);
        }
        const auto copies = Array(out, {3}, type, base + UInt(4));
        copies.Store(UInt(0), xs[full]);
        copies.Store(UInt(1), local[slot]);
        copies.Store(UInt(2), At(zeros, {lane % UInt(2), column}));
    });
}

/**
 * @brief Reject invalid rank, format, width and atomicity before device compilation.
 * @throws std::runtime_error If any invalid recording unexpectedly succeeds.
 */
void CheckInvalid() {
    /*
     * Every callback must fail during recording, before any backend or
     * optimization can remove an unused access.
     */
    const auto reject = [](const auto& record) {
        try {
            (void)Kernel([&] {
                /*
                 * An otherwise valid program must survive Finish() if the
                 * operation forgets its own validation.
                 */
                Buffer("guard").Store(Tid(), Constant(0));
                record();
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Invalid typed storage program accepted");
    };
    reject([] { (void)LowerBound(Zeros({2, 3}), Constant(0)); });
    reject([] { (void)LowerBound(Input("values"), UInt(1)); });
    reject([] { (void)LowerBound(Input("values"), Float64(1)); });
    reject([] { (void)LowerBound(Zeros({3}, ScalarType::I16), UInt(1)); });
    reject(
        [] { (void)LowerBound(Zeros({3}), UInt(0), Integer(IntegerType::I32, 2), Constant(0)); });
    reject([] { (void)Array(Table("xs"), {65536, 32768}, ScalarType::F64); });
    reject([] { (void)Array(Empty({3}, ScalarType::U32), {2}, ScalarType::U64); });
    reject([] { (void)Array(Empty({2}, ScalarType::I64), {3}, ScalarType::U32, UInt(2)); });
    reject([] { Empty({3}, ScalarType::BF16).Store(UInt(0), Float16(1.0f)); });
    reject([] { Empty({1}, ScalarType::I64).Store(UInt(0), Float64(0.0)); });
    reject([] { (void)AtomicBuffer("wide", 3, ScalarType::I64); });
    reject(
        [] { (void)AtomicLoad(Array(AtomicBuffer("words", 4), {2}, ScalarType::F64), UInt(0)); });
    reject([] { (void)AtomicMin(AtomicBuffer("x", 2, ScalarType::F16), UInt(0), Float16(1.0f)); });
    reject([] {
        (void)AtomicExchange(AtomicBuffer("x", 2, ScalarType::BF16), UInt(0), BFloat16(1.0f));
    });
    reject([] {
        (void)AtomicAdd(AtomicBuffer("x", 2, ScalarType::I8), UInt(0), Integer(IntegerType::I8, 1));
    });
    reject([] {
        (void)AtomicGrad(
            AtomicOp::ADD,
            AtomicBuffer("x", 2, ScalarType::F16),
            UInt(0),
            Float16(1.0f),
            BFloat16(1.0f));
    });
}

/**
 * @brief Reuse the same searches across dense, strided and empty input bindings.
 * @param computer Device executing the two searches and validating mismatched ranks.
 * @throws std::runtime_error For incorrect results, accepted matrices or premature writes.
 */
void CheckSearchViews(const Computer& computer) {
    /*
     * Bind the source second so rank checks cannot accidentally inspect
     * the first array or the launch shape instead of the search table.
     */
    const auto           kernel = Kernel([] {
        const auto out  = Buffer("result");
        const auto xs   = Input("sorted");
        const auto key  = Constant(3);
        const auto full = Warp::Apply("lower_bound", std::array{xs, key});
        const auto part = LowerBound(xs, UInt(0), Size(xs), key);
        out.Store(Tid(), Float(full + part));
    });
    std::array<float, 6> data{5, 4, 3, 3, 2, 1}, result{};
    const View           table(data);
    const View           matrix(result, {2, 3});
    computer.Run(kernel, {matrix, table.Flip(0)});
    if (!std::ranges::all_of(result, [](float x) { return x == 4; })) {
        throw std::runtime_error("Incorrect strided lower bound");
    }
    computer.Run(kernel, {matrix, table.Slice(0, 1, 0)});
    if (result != std::array<float, 6>{}) {
        throw std::runtime_error("Incorrect empty lower bound");
    }

    /*
     * A later malformed search must invalidate the whole graph before
     * the first step can overwrite the caller's previous results.
     */
    const auto      first = Kernel([] { Buffer("result").Store(Tid(), Constant(7)); });
    const TaskGraph graph{first, kernel};
    const auto      reject = [&](const auto& submit) {
        result.fill(-1);
        try {
            submit();
        } catch (const std::invalid_argument& error) {
            if (std::string_view(error.what()) == "Unexpected input rank: sorted" &&
                std::ranges::all_of(result, [](float x) { return x == -1; })) {
                return;
            }
            throw;
        }
        throw std::runtime_error("Accepted a multidimensional search table");
    };
    const std::array<std::span<float>, 2> buffers{result, data};
    constexpr std::array                  kShape{2u, 3u};
    reject([&] { computer.Run(kernel, Dispatch{6, buffers, {}, kShape}); });
    reject([&] { computer.Run(kernel, {View(result), View(data, {3, 2})}); });
    reject([&] { computer.Run(kernel, {View(result), View(std::span<float>{}, {0, 3})}); });
    reject([&] { computer.Run(graph, {View(result), View(data, {3, 2})}); });
}

/**
 * @brief Verify alias extents, physical tail guards, word order and private wide updates.
 * @param computer Device on which to execute the checks.
 * @throws std::runtime_error When any sentinel or observation differs.
 */
void CheckStorage(const Computer& computer) {
    /*
     * The final physical word has no partner. Neither an unpaired read
     * nor a wrapping logical offset may access a live slot.
     */
    constexpr std::array<std::uint32_t, 3>  kInput{0x10203040, 0x50607080, 0x98badcfe};
    constexpr std::array<std::uint32_t, 16> kExpected{
        0x10203040,
        0x50607080,
        0x99u,
        0,
        0,
        0,
        0,
        0,
        0,
        0,
        0x50607080,
        0x10203040,
        2,
        0x10203041,
        0x50607080,
        0x99u};
    const auto                    kernel = Kernel([] {
        const auto input = Table("input");
        const auto state = AtomicBuffer("state", 16);
        const auto cells = Array(state, {2}, ScalarType::U64, UInt(0));
        const auto raw   = Array(input, {2}, ScalarType::U64);
        const auto pair  = raw[UInt(0)];
        cells.Store(UInt(0), pair);

        /*
         * The source and destination each end halfway through an element.
         * A partial write here would corrupt the sentinel at word fifteen.
         */
        const auto end = Array(state, {1}, ScalarType::U64, UInt(15));
        end.Store(UInt(0), pair);
        (void)AtomicExchange(state, UInt(3), LowWord(raw[UInt(1)]));
        (void)AtomicExchange(state, UInt(4), HighWord(raw[UInt(1)]));
        (void)AtomicExchange(state, UInt(5), LowWord(end[UInt(0)]));
        (void)AtomicExchange(state, UInt(6), HighWord(end[UInt(0)]));
        const auto wrap = Array(state, {2}, ScalarType::U64, UInt(UINT32_MAX));
        wrap.Store(UInt(1), Integer(IntegerType::U64, 0xdeadbeeff00d1234ull));
        (void)AtomicExchange(state, UInt(7), LowWord(wrap[UInt(1)]));

        /*
         * The end of one alias is not the end of the physical allocation.
         * Exercise typed private CAS through a word alias and compare both halves.
         */
        const auto wide  = Zeros({2}, ScalarType::U64);
        const auto slots = Array(wide, {4}, ScalarType::U32);
        wide.Store(UInt(1), pair);
        wide.Store(UInt(UINT32_MAX), pair);
        const auto next = pair + Integer(IntegerType::U64, 1);
        const auto old  = AtomicCas(wide, UInt(1), pair, next);
        (void)AtomicExchange(state, UInt(8), slots[UInt(0)]);
        (void)AtomicExchange(state, UInt(9), slots[UInt(1)]);
        (void)AtomicExchange(state, UInt(10), HighWord(old));
        (void)AtomicExchange(state, UInt(11), LowWord(old));
        (void)AtomicExchange(state, UInt(12), Size(wide));
        (void)AtomicExchange(state, UInt(13), slots[UInt(2)]);
        (void)AtomicExchange(state, UInt(14), slots[UInt(3)]);
    });
    std::array<std::uint32_t, 16> result{};
    result.fill(0x99u);
    const std::array<std::span<const std::uint32_t>, 1> tables{kInput};
    const std::array<std::span<std::uint32_t>, 1>       buffers{result};
    computer.Run(kernel, Dispatch{1, {}, {}, {}, tables, buffers});
    if (result != kExpected) {
        throw std::runtime_error("Incorrect wide array alias or bounds handling");
    }
}

/**
 * @brief Replay every type and require all device outputs to match independently.
 * @param path Fixture created by the pinned Warp CPU kernels.
 * @param devices Reusable contexts in CPU-first order.
 * @throws std::runtime_error For malformed fixtures, execution errors or differing words.
 */
void Replay(const char* path, const std::vector<Computer>& devices) {
    CheckInvalid();
    std::ifstream input(path);
    unsigned      lanes = 0, seed = 0;
    for (unsigned k = 0; k < kTypes.size(); ++k) {
        /*
         * All records use the same dimensions and seed. Cap sizes before multiplying.
         */
        std::string   name;
        std::uint64_t size = 0, run = 0;
        if (!(input >> name >> size >> run) || name != kNames[k] || size < 128 || size > 1048576 ||
            run > UINT32_MAX || (k && (lanes != size || seed != run))) {
            throw std::runtime_error("Invalid search header");
        }
        lanes                = static_cast<unsigned>(size);
        seed                 = static_cast<unsigned>(run);
        const unsigned count = lanes >= 65543 ? 65539 : 73;
        const unsigned words = name.ends_with("64") ? 2 : 1;
        const unsigned width = 4 + 3 * words;
        const bool     raw   = lanes == 257 && (seed == 393482651u || seed == 2143581077u);

        /*
         * Reject out-of-range words before submitting any data to a backend.
         */
        const auto read = [&](unsigned length) {
            std::vector<std::uint32_t> data(length);
            for (auto& word : data) {
                std::uint64_t value = 0;
                if (!(input >> value) || value > UINT32_MAX) {
                    throw std::runtime_error("Invalid search word");
                }
                word = static_cast<std::uint32_t>(value);
            }
            return data;
        };
        const auto                                          values   = read(count * words);
        const auto                                          keys     = read(lanes * words);
        const auto                                          bounds   = read(lanes * 2);
        const auto                                          expected = read(lanes * width);
        const std::array<std::span<const std::uint32_t>, 3> tables{values, keys, bounds};
        const auto kernel = Program(kTypes[k], count, lanes, width);
        for (const auto& computer : devices) {
            /*
             * Poison each output with its own inverted reference. An unwritten
             * slot must fail even when the correct output is zero.
             */
            const auto& device = computer.Target();
            auto        actual = expected;
            for (auto& word : actual) {
                word = ~word;
            }
            const std::array<std::span<std::uint32_t>, 1> buffers{actual};
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers});
            unsigned differences = 0;
            for (unsigned j = 0; j < expected.size(); ++j) {
                if (actual[j] == expected[j]) {
                    continue;
                }
                if (++differences == 1) {
                    std::cerr << "Search mismatch " << Name(device.backend_) << ' ' << name
                              << " lane " << j / width << " column " << j % width << " Warp 0x"
                              << std::hex << expected[j] << " device 0x" << actual[j] << std::dec
                              << '\n';
                }
            }
            std::cout << "PARALLIX_SEARCH," << Name(device.backend_) << ',' << device.index_ << ','
                      << name << ',' << lanes << ',' << seed << ',' << actual.size() << ','
                      << differences;
            if (raw) {
                for (const auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << '\n';
            if (differences) {
                throw std::runtime_error("Search comparison failed");
            }
        }
    }
    if ((input >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing search fixture data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Compare all scalar array programs on the requested devices.
 * @param argc Command-line length.
 * @param argv Optional mode and fixture path.
 * @return Zero only when all selected devices match exactly.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional fixture path");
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
        for (const auto& computer : computers) {
            CheckSearchViews(computer);
            CheckStorage(computer);
        }
        Replay(argc == 3 ? argv[2] : "benchmark/parallix/search-reference.txt", computers);
        std::cout << "Search checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
