/**
 * @file gemm.cc
 * @brief Compare rectangular products, scaled updates and gradients against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/float16.h>
#include <parallix/core/nodes/float64.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/tile-view.h>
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
 * @brief Match one fixed Warp program with its logical dimensions and scale factors.
 */
struct Case {
    /**
     * @brief Identifier used in the trace and the raw result file.
     */
    std::string_view name_;
    /**
     * @brief Number of left rows, contracted columns and right columns.
     */
    int m_, k_, n_;
    /**
     * @brief Select an output argument instead of returning a fresh product.
     */
    bool update_;
    /**
     * @brief Coefficients of the product and the previous output, respectively.
     */
    float alpha_, beta_;
};

/**
 * @brief Construct one graph for a batch of products and their three input gradients.
 * @param test Dimensions, update mode and scales recorded in the fixture.
 * @param lanes Number of input lanes including padding.
 * @return Graph exporting exact FP32 words.
 * @throws std::logic_error For invalid graph operations or changed result shape.
 */
Kernel Probe(const Case& test, unsigned lanes) {
    return Kernel([&] {
        /*
         * Inputs and seeds have distinct physical footprints. Exercise
         * both dense inputs and views whose axes are reversed.
         */
        const auto table = Table("input");
        const auto out   = AtomicBuffer("output", lanes * 4);
        const auto index = Tid() * UInt(4);
        const auto read  = [&](unsigned i) { return AsFloat(ReadWord(table, index + UInt(i))); };
        const auto x = read(0), y = read(1), z = read(2), seed = read(3);
        const auto [name, m, k, n, update, alpha, beta] = test;
        const auto transposed                           = name == "transposed" || name == "view";
        const auto a =
            transposed ? TileTranspose(TileFromLanes({k, m}, x)) : TileFromLanes({m, k}, x);
        const auto b =
            transposed ? TileTranspose(TileFromLanes({n, k}, y)) : TileFromLanes({k, n}, y);
        const TileShape shape{m, n};
        Value           result{};
        if (!update) {
            result =
                alpha == 1 ? Warp::Apply("tile_matmul", std::array{a, b}) : TileMatMul(a, b, alpha);
        } else {
            const auto c = name == "empty" ? TileEmpty(shape) : TileFromLanes(shape, z);
            TileMatMulInplace(a, b, c, alpha, beta);
            result = c;
        }
        if (TileShapeOf(result) != shape) {
            throw std::logic_error("Changed product dimensions");
        }

        /*
         * Mutate a shared source after the forward pass to expose reverse
         * sweeps that accidentally read live storage instead of snapshots.
         */
        const auto product = TileRead(result);
        if (transposed) {
            TileAssign(a, TileFromLanes({m, k}, Constant(19)));
        }
        const auto       grad = Gradients(product, std::array{x, y, z}, seed);
        const std::array fields{product, grad[0], grad[1], grad[2]};
        for (unsigned i = 0; i < fields.size(); ++i) {
            (void)AtomicExchange(out, index + UInt(i), AsUInt(fields[i]));
        }
    });
}

/**
 * @brief Exercise both error-only overloads at every complex input precision.
 * @throws std::runtime_error For a missing or unrelated rejection.
 */
void RejectComplex() {
    for (int bits : {16, 32, 64}) {
        for (bool update : {true, false}) {
            try {
                (void)Kernel([&] {
                    Buffer("result").Store(Tid(), Constant(0));
                    const auto component = [&](float x) {
                        if (bits == 16) {
                            return Float16(x);
                        }
                        return bits == 32 ? Constant(x) : Float64(static_cast<double>(x));
                    };
                    const auto       pair = Vec({component(1), component(2)});
                    const std::array args{pair, pair, pair};
                    (void)Warp::Apply("tile_matmul", std::span(args).first(update ? 3 : 2));
                });
            } catch (const std::invalid_argument& error) {
                if (!std::string_view(error.what())
                         .starts_with("tile_matmul() does not support complex tiles")) {
                    throw;
                }
                std::cout << "PARALLIX_COMPLEX_REJECTION," << (update ? "update" : "return") << bits
                          << ',' << error.what() << std::endl;
                continue;
            }
            throw std::runtime_error("Unexpected complex matrix multiplication");
        }
    }
}

/**
 * @brief Reject malformed ranks, mismatched inner dimensions and oversized results.
 * @throws std::runtime_error For an accepted invalid layout.
 */
void Contracts() {
    const auto reject = [](auto call) {
        try {
            (void)Kernel([&] {
                Buffer("result").Store(Tid(), Constant(0));
                call();
            });
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Invalid product accepted");
    };
    const auto tile = [](const TileShape& shape) { return TileFromLanes(shape, Constant(1)); };
    reject([&] { (void)TileMatMul(tile({2, 3}), tile({2, 3})); });
    reject([&] { (void)TileMatMul(tile({8}), tile({8, 2})); });
    reject([&] { (void)TileMatMul(tile({9, 1}), tile({1, 8})); });
    reject([&] { TileMatMulInplace(tile({2, 3}), tile({3, 4}), tile({4, 2}), 1, 0); });
    reject([&] { TileMatMulInplace(tile({8, 8}), tile({8, 8}), Constant(1)); });
    RejectComplex();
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
            throw std::runtime_error("Invalid gemm reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from gemm-reference.py.
 * @param devices Ordered execution targets.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices) {
    unsigned lanes = 0, seed = 0;
    if (!(stream >> lanes >> seed) || lanes % 64 || lanes < 512 || lanes > 1000000) {
        throw std::runtime_error("Invalid gemm batch");
    }
    /*
     * Match the exact program order before resolving any output columns.
     */
    constexpr std::array<Case, 16> kCases{
        {
         {"scalar", 1, 1, 1, false, 1.0f, 0.0f},
         {"outer", 8, 1, 8, false, 1.0f, 0.0f},
         {"wide", 1, 1, 64, false, 1.0f, 0.0f},
         {"tall", 64, 1, 1, false, 1.0f, 0.0f},
         {"inner", 1, 64, 1, false, 1.0f, 0.0f},
         {"scaled", 3, 7, 5, false, -1.3f, 0.0f},
         {"full", 8, 8, 8, false, 1.0f, 0.0f},
         {"transposed", 4, 9, 6, false, 1.0f, 0.0f},
         {"add", 8, 8, 8, true, 1.0f, 1.0f},
         {"subtract", 2, 11, 5, true, 0.5f, -1.3f},
         {"blend", 5, 3, 12, true, -1.3f, 0.7f},
         {"zero", 3, 13, 4, true, -1.3f, 0.0f},
         {"negative-zero", 6, 7, 8, true, 1.0f, -0.0f},
         {"zero-product", 7, 8, 6, true, 0.0f, -0.25f},
         {"view", 2, 31, 2, true, -0.375f, 0.875f},
         {"empty", 7, 4, 9, true, -0.5f, 0.0f},
         }
    };
    unsigned total = 0;
    for (const auto& test : kCases) {
        std::string name;
        if (!(stream >> name) || name != test.name_) {
            throw std::runtime_error("Unexpected matrix product program");
        }

        /*
         * Four interleaved input words map to one product and three slopes.
         */
        constexpr unsigned kWidth   = 4;
        const auto         input    = Words(stream, lanes * kWidth);
        const auto         expected = Words(stream, lanes * kWidth);
        const auto         kernel   = Probe(test, lanes);
        for (const auto& computer : devices) {
            /*
             * Poison even zero result slots. A missing write must always fail.
             */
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
                    std::cerr << name << " " << Name(device.backend_) << " row " << i / kWidth
                              << " field " << i % kWidth << " expected " << expected[i]
                              << " actual " << output[i] << '\n';
                }
            }
            total += errors;
            std::cout << "PARALLIX_GEMM," << Name(device.backend_) << ',' << device.index_ << ','
                      << name << ',' << lanes << ',' << seed << ',' << output.size() << ','
                      << errors;
            if (lanes == 512 && seed == 791621) {
                for (auto word : output) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Gemm comparison failed");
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
        std::ifstream         input(argc == 3 ? argv[2] : "benchmark/parallix/gemm-reference.txt");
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
        std::cout << "Gemm checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
