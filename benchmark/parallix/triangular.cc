/**
 * @file triangular.cc
 * @brief Check small Cholesky and triangular solves and their supported Warp adjoints.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/tile-factor.h>
#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/tape.h>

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
 * @brief Describe one program and the layout of its Warp reference.
 */
struct Case {
    /**
     * @brief Unique fixture name.
     */
    std::string_view name_;

    /**
     * @brief Warp operation name.
     */
    std::string_view operation_;

    /**
     * @brief Matrix order.
     */
    int side_;

    /**
     * @brief Number of output columns. One denotes a vector RHS.
     */
    int columns_;

    /**
     * @brief Select upper storage for Cholesky calls.
     */
    bool upper_;

    /**
     * @brief Number of output words per lane, including derivatives.
     */
    unsigned width_;
};

/**
 * @brief Programs in the order recorded by triangular-reference.py.
 */
constexpr Case kCases[] = {
    {               "chol",               "tile_cholesky", 8,  8, false, 2},
    {         "chol-upper",               "tile_cholesky", 5,  5,  true, 2},
    {       "chol-inplace",       "tile_cholesky_inplace", 8,  8,  true, 1},
    {          "chol-keep",       "tile_cholesky_inplace", 3,  3, false, 1},
    {              "solve",         "tile_cholesky_solve", 8,  8, false, 1},
    {       "solve-vector",         "tile_cholesky_solve", 5,  1,  true, 1},
    {      "solve-inplace", "tile_cholesky_solve_inplace", 5,  3, false, 1},
    {"solve-inplace-upper", "tile_cholesky_solve_inplace", 8,  8,  true, 1},
    {              "lower",            "tile_lower_solve", 8,  8, false, 3},
    {       "lower-vector",            "tile_lower_solve", 3,  1, false, 3},
    {         "lower-many",            "tile_lower_solve", 5,  3, false, 3},
    {      "lower-inplace",    "tile_lower_solve_inplace", 8,  8, false, 1},
    {              "upper",            "tile_upper_solve", 8,  8,  true, 1},
    {       "upper-vector",            "tile_upper_solve", 5,  1,  true, 1},
    {      "upper-inplace",    "tile_upper_solve_inplace", 5,  3,  true, 1},
    {             "scalar",            "tile_lower_solve", 1,  1, false, 3},
    {               "pair",               "tile_cholesky", 2,  2, false, 2},
    {               "wide",            "tile_lower_solve", 4, 16, false, 3},
    {              "chain",            "tile_lower_solve", 6,  4, false, 3},
    {              "seven",         "tile_cholesky_solve", 7,  9, false, 1},
};

/**
 * @brief Build a single cooperative dispatch for the forward and requested adjoints.
 * @param test Matrix and right-hand side layout.
 * @param lanes Padded count, one workgroup per system.
 * @return One graph emitting all observed words.
 * @throws std::logic_error For unexpected outputs or an invalid derivative.
 */
Kernel Probe(const Case& test, unsigned lanes) {
    return Kernel([&] {
        const auto data = Table("input");
        const auto out  = AtomicBuffer("output", lanes * test.width_);
        const auto read = [&](unsigned j) {
            return AsFloat(ReadWord(data, Tid() * UInt(3) + UInt(j)));
        };
        const auto         n = test.side_, m = test.columns_;
        const auto         a = read(0), y = read(1), seed = read(2);
        const auto         matrix = TileFromLanes({n, n}, a);
        const auto         op     = test.operation_;
        const bool         solve  = op.find("solve") != std::string_view::npos;
        const auto         shape  = m == 1 ? TileShape{n} : TileShape{n, m};
        std::vector<Value> args{matrix};
        if (test.name_ == "chain") {
            args[0] = TileCholesky(matrix);
        }
        if (solve) {
            args.push_back(TileFromLanes(shape, y));
        }
        auto result = args.back();
        if (op.starts_with("tile_cholesky")) {
            args.push_back(UInt(test.upper_));
            if (test.name_ == "chol-keep") {
                args.push_back(UInt(0));
            }
        }
        if (op.ends_with("_inplace")) {
            if (!Warp::ApplyComponents(op, args).empty()) {
                throw std::logic_error("Unexpected in-place result");
            }
        } else {
            result = Warp::Apply(op, args);
        }
        if (TileShapeOf(result) != shape) {
            throw std::logic_error("Changed solution shape");
        }
        std::vector<Value> values{TileRead(result)};
        if (test.name_ == "chain") {
            /*
             * A later write through an alias must not corrupt the factor
             * snapshot captured by either reverse rule.
             */
            TileAssign(args.front(), matrix);
        }
        if (test.width_ == 2) {
            values.push_back(Grad(values.front(), a, seed));
        } else if (test.width_ == 3) {
            const auto slopes = Gradients(values.front(), std::array{a, y}, seed);
            values.insert(values.end(), slopes.begin(), slopes.end());
        }
        for (unsigned j = 0; j < values.size(); ++j) {
            const auto index = Tid() * UInt(test.width_) + UInt(j);
            (void)AtomicExchange(out, index, AsUInt(values[j]));
        }
    });
}

/**
 * @brief Reject malformed shapes, operand types and nonliteral options before dispatch.
 * @throws std::runtime_error For an accepted invalid graph.
 */
void Contracts() {
    const auto reject = [](auto call) {
        try {
            (void)Kernel([&] {
                Buffer("result").Store(Tid(), Constant(0));
                call();
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Accepted invalid triangular operands");
    };
    reject([] { (void)TileCholesky(TileFromLanes({2, 3}, Constant(1))); });
    reject([] { (void)TileCholesky(TileFromLanes({4, 4}, UInt(1))); });
    reject([] {
        (void)TileLowerSolve(TileFromLanes({3, 3}, Constant(1)), TileFromLanes({4}, Constant(1)));
    });
    reject([] {
        (void)TileUpperSolve(
            TileFromLanes({3, 3}, Constant(1)), TileFromLanes({3, 1, 2}, Constant(1)));
    });
    reject([] { (void)TileCholeskySolve(TileFromLanes({4, 4}, Constant(1)), Constant(1)); });
    reject([] {
        const auto a = TileFromLanes({2, 2}, Constant(1));
        (void)Warp::ApplyComponents("tile_cholesky_inplace", std::array{a, UInt(0), Tid()});
    });
}

/**
 * @brief Read one bounded column of unsigned reference words.
 * @param stream Text file generated by Warp CPU.
 * @param size Expected word count.
 * @return Owned data for the duration of a synchronous dispatch.
 * @throws std::runtime_error For a short or malformed column.
 */
std::vector<std::uint32_t> Words(std::istream& stream, std::size_t size) {
    std::vector<std::uint32_t> values(size);
    for (auto& word : values) {
        std::uint64_t value = 0;
        if (!(stream >> value) || value > UINT32_MAX) {
            throw std::runtime_error("Invalid triangular reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Split the chained fixture across two kernels and check the entire resident reverse pass.
 * @param computer Selected device and transfer counters.
 * @param input Packed matrix, RHS and seed columns.
 * @param expected Solution, matrix adjoint and RHS adjoint from the same Warp program.
 * @param seed Fixture seed for the report.
 * @throws std::runtime_error For staging, extra reverse submissions or altered output bits.
 */
void Resident(
    const Computer&                computer,
    std::span<const std::uint32_t> input,
    std::span<const std::uint32_t> expected,
    unsigned                       seed) {
    const auto lanes  = input.size() / 3;
    const auto upload = [&](unsigned field) {
        std::vector<float> column(lanes);
        for (std::size_t i = 0; i < lanes; ++i) {
            column[i] = std::bit_cast<float>(input[i * 3 + field]);
        }
        return computer.Upload(column);
    };
    const auto a = upload(0), y = upload(1), weights = upload(2);
    const auto before = computer.ArrayTransfers();
    Tape       tape(computer);
    const auto factor = tape.Map(a, [](Value x) { return TileCholesky(TileFromLanes({6, 6}, x)); });
    const auto solution = tape.Map(factor, y, [](Value l, Value rhs) {
        return TileLowerSolve(TileFromLanes({6, 6}, l), TileFromLanes({6, 4}, rhs));
    });
    const auto forward  = computer.ArrayTransfers();
    const auto [da, dy] = tape.Gradients(solution, std::array{a, y}, weights);
    const auto pending  = computer.ArrayTransfers();
    const auto batches  = pending.submissions_ - forward.submissions_;
    if (pending.downloaded_bytes_ != before.downloaded_bytes_ ||
        pending.uploaded_bytes_ != before.uploaded_bytes_ ||
        (forward.submissions_ > before.submissions_ && batches != 1)) {
        throw std::runtime_error("Unexpected staged solve or reverse submission count");
    }
    const std::array outputs{solution, da, dy};
    for (unsigned j = 0; j < outputs.size(); ++j) {
        const auto values = outputs[j].Get();
        for (std::size_t i = 0; i < lanes; ++i) {
            if (std::bit_cast<std::uint32_t>(values.at(i)) != expected[i * 3 + j]) {
                throw std::runtime_error(
                    "Resident triangular mismatch in field " + std::to_string(j) + " at lane " +
                    std::to_string(i));
            }
        }
    }
    if (computer.ArrayTransfers().downloaded_bytes_ !=
        before.downloaded_bytes_ + expected.size_bytes()) {
        throw std::runtime_error("Unexpected download size for triangular gradients");
    }
    const auto& target = computer.Target();
    std::cout << "PARALLIX_SOLVE_TAPE," << Name(target.backend_) << ',' << target.index_ << ','
              << lanes << ',' << seed << ',' << expected.size() << ",0,0," << batches << std::endl;
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from triangular-reference.py.
 * @param devices Ordered execution targets.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices) {
    unsigned lanes = 0, seed = 0;
    if (!(stream >> lanes >> seed) || lanes % 64 || lanes < 256 || lanes > 1000000) {
        throw std::runtime_error("Invalid triangular batch");
    }
    unsigned total = 0;
    for (const auto& test : kCases) {
        std::string name;
        if (!(stream >> name) || name != test.name_) {
            throw std::runtime_error("Unexpected triangular program");
        }
        const auto width    = test.width_;
        const auto input    = Words(stream, lanes * 3);
        const auto expected = Words(stream, lanes * width);
        const auto kernel   = Probe(test, lanes);
        for (const auto& computer : devices) {
            /*
             * Poison even zero result slots. A missing write must always fail.
             */
            if (test.name_ == "chain") {
                Resident(computer, input, expected, seed);
            }
            const auto& device = computer.Target();
            auto        output = expected;
            for (auto& word : output) {
                word = ~word;
            }
            const std::array tables{std::span(input)};
            const std::array buffers{std::span(output)};
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers});
            unsigned errors = 0;
            for (std::size_t i = 0; i < output.size(); ++i) {
                if (output[i] != expected[i] && ++errors <= 10) {
                    std::cerr << name << " " << Name(device.backend_) << " row " << i / width
                              << " field " << i % width << " expected " << expected[i] << " actual "
                              << output[i] << '\n';
                }
            }
            total += errors;
            std::cout << "PARALLIX_TRIANGULAR," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << lanes << ',' << seed << ',' << output.size() << ','
                      << errors;
            if (lanes == 256 && seed == 2855771) {
                for (auto word : output) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Triangular comparison failed");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the selected set of hardware and software adapters.
 * @param argc Argument count including the program name.
 * @param argv Optional cpu or all mode and reference path.
 * @return Zero for a complete run.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional reference path");
        }
        std::ifstream input(argc == 3 ? argv[2] : "benchmark/parallix/triangular-reference.txt");
        std::vector<Computer> devices;
        devices.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& target : Devices()) {
                if (target.backend_ != Backend::CPU && !IsTensorBackend(target.backend_)) {
                    devices.emplace_back(target);
                }
            }
        }
        Contracts();
        Replay(input, devices);
        std::cout << "Triangular checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
