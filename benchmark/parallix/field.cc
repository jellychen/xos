/**
 * @file field.cc
 * @brief Compare random sampling, Perlin fields and curl derivatives with Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/array.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/integer.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/noise.h>
#include <parallix/core/nodes/random.h>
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
 * @brief Input words for seed, offset, xyzt, periods, octave controls and three cotangents.
 */
constexpr unsigned kStride = 16;

/**
 * @brief Cumulative distribution with a repeated boundary and an empty initial bin.
 */
constexpr std::array kCdf{0.f, .125f, .125f, .25f, .5f, .75f, .9375f, 1.f};

/**
 * @brief Read an exact number of little-endian fixture words.
 * @param input Binary stream at the next block.
 * @param size Number of words required.
 * @return Checked host words.
 * @throws std::runtime_error For a truncated block.
 */
std::vector<std::uint32_t> ReadBlock(std::istream& input, std::size_t size) {
    /*
     * The producer writes little-endian IEEE payloads without native padding.
     */
    std::vector<std::uint32_t> words(size);
    if (!input.read(reinterpret_cast<char*>(words.data()), size * sizeof(std::uint32_t))) {
        throw std::runtime_error("Incomplete random field fixture");
    }
    if constexpr (std::endian::native == std::endian::big) {
        for (auto& word : words) {
            word =
                (word >> 24) | ((word >> 8) & 0xff00u) | ((word << 8) & 0xff0000u) | (word << 24);
        }
    }
    return words;
}

/**
 * @brief Draw every sample component and snapshot the state before the next call.
 * @param name Either the stream test or one of the two angular math policies.
 * @param source Immutable table of per-lane words.
 * @return One row of raw observations in program order.
 * @throws std::logic_error For an invalid named operation or graph.
 */
std::vector<Value> Draw(std::string_view name, Value source) {
    /*
     * Ensure every call advances a single local exactly once per sample.
     * The second group starts from a raw stream instead of hashing it again.
     */
    const auto         first = Tid() * UInt(kStride);
    const auto         seed  = ReadWord(source, first);
    std::vector<Value> out;
    const auto         sample = [&](std::string_view op, Value state) {
        for (auto component : Warp::ApplyComponents(op, std::array{state})) {
            out.push_back(AsUInt(component));
        }
        out.push_back(state.Get());
    };
    if (name == "stream") {
        const auto offset = ReadWord(source, first + UInt(1));
        out.push_back(Warp::Apply("rand_init", std::array{seed}).Get());
        const auto state = Warp::Apply("rand_init", std::array{seed, offset});
        out.push_back(state.Get());
        out.push_back(Warp::Apply("randu", std::array{state, UInt(119), UInt(4294967281u)}));
        out.push_back(state.Get());
        sample("randf", state);
        out.push_back(
            AsUInt(Warp::Apply("randf", std::array{state, Constant(-2.7f), Constant(17.4f)})));
        out.push_back(state.Get());
        const auto cdf = Array(Table("cdf"), {kCdf.size()}, ScalarType::F32);
        out.push_back(Warp::Apply("sample_cdf", std::array{state, cdf}));
        out.push_back(state.Get());
        sample("sample_triangle", state);
        sample("sample_unit_square", state);
        sample("sample_unit_cube", state);
    } else {
        const auto state = Local(seed);
        for (auto op :
             {"randn",
              "sample_unit_ring",
              "sample_unit_disk",
              "sample_unit_sphere_surface",
              "sample_unit_sphere",
              "sample_unit_hemisphere_surface",
              "sample_unit_hemisphere"}) {
            sample(op, state);
        }
    }
    return out;
}

/**
 * @brief Differentiate one independent field against every input parameter.
 * @param name Warp operation name.
 * @param axes Coordinate dimension.
 * @param source Packed inputs and output cotangents.
 * @param flat Use flattened coordinate arguments instead of a shaped vector.
 * @return Forward words, position derivatives, state and applicable control derivatives.
 * @throws std::logic_error For invalid types, dimensions or derivatives.
 */
std::vector<Value> Differentiate(std::string_view name, unsigned axes, Value source, bool flat) {
    /*
     * Shaped and flat calls reference the same scalar handles. A missing
     * gradient on the fourth input would still fail a three-component curl.
     */
    const auto base = Tid() * UInt(kStride);
    const auto word = [&](unsigned col) { return ReadWord(source, base + UInt(col)); };
    const auto read = [&](unsigned start, unsigned size) {
        std::vector<Value> result;
        for (unsigned i = 0; i < size; ++i) {
            result.push_back(AsFloat(word(start + i)));
        }
        return result;
    };
    const auto         coords = read(2, axes);
    const auto         point  = axes == 1 ? coords.front() : Vec(coords);
    const auto         state  = word(0);
    std::vector<Value> args{state}, inputs{point, state};
    if (flat) {
        args.insert(args.end(), coords.begin(), coords.end());
    } else {
        args.push_back(point);
    }

    /*
     * Periods and octave controls must return explicit zero gradients.
     * Use unrelated nonzero weights on all output components.
     */
    if (name == "pnoise") {
        for (unsigned j = 0; j < axes; ++j) {
            inputs.push_back(word(6 + j));
        }
    } else if (name == "curlnoise") {
        inputs.insert(inputs.end(), {word(10), AsFloat(word(11)), AsFloat(word(12))});
    }
    args.insert(args.end(), inputs.begin() + 2, inputs.end());
    const auto result = Warp::Apply(name, args);
    const auto curl   = name == "curlnoise";
    const auto seed   = curl ? Vec(read(13, std::min(3u, axes))) : AsFloat(word(13));
    const auto slopes = Gradients(result, inputs, seed);

    /*
     * Forward coordinates and derivatives retain their original f32 payloads.
     * Discrete state and period adjoints are raw integer words.
     */
    std::vector<Value> words;
    const auto         append = [&](Value value, bool shaped) {
        if (shaped) {
            for (auto v : Components(value)) {
                words.push_back(AsUInt(v));
            }
        } else {
            words.push_back(AsUInt(value));
        }
    };
    append(result, curl);
    append(slopes[0], axes > 1);
    for (std::size_t j = 1; j < slopes.size(); ++j) {
        words.push_back(curl && j >= 3 ? AsUInt(slopes[j]) : LowWord(slopes[j]));
    }
    return words;
}

/**
 * @brief Reject malformed field arguments and test stream capture before a later draw.
 * @param computers Selected general-purpose adapters.
 * @throws std::runtime_error If a malformed operation succeeds or a seed is replayed late.
 */
void CheckArguments(std::span<const Computer> computers) {
    /*
     * Repeated shaped handles must accumulate through composed gradients.
     * The later draw cannot modify the immutable seed at the field call.
     */
    const auto program = Kernel([] {
        const auto state  = RandInit(UInt(981));
        const auto before = state.Get(), x = Constant(-1.75f);
        const auto p      = Vec({x, x});
        const auto reject = [](auto action) {
            try {
                (void)action();
            } catch (const std::logic_error&) {
                return;
            }
            throw std::runtime_error("Invalid field arguments accepted");
        };
        reject([&] { return Noise(state, Mat(2, 2, std::array{x, x, x, x})); });
        reject([&] { return Noise(state, Vec(5, x)); });
        reject([&] { return Noise(state, Vec(4, UInt(2))); });
        reject([&] { return PNoise(state, p, {UInt(2)}); });
        reject([&] { return Warp::Apply("pnoise", std::array{state, x, x, UInt(2)}); });
        reject([&] { return PNoise(state, x, UInt(0)); });
        reject([&] { return PNoise(state, x, UInt(UINT32_MAX)); });
        reject([&] { return CurlNoise(state, p, UInt(1), x, UInt(1)); });
        reject([&] { return CurlNoise(state, x); });
        reject([&] { return CurlNoise(state, p, x, x, x); });

        /*
         * Differentiate through a scalar consumer of one curl component.
         * A fresh seed and explicit component weights must give the same slope.
         */
        const auto       field      = CurlNoise(state, p);
        const auto       expression = field[1] * 3.0f;
        const auto       advanced   = RandU(state);
        const auto       actual     = Grad(expression, x);
        const auto       other      = Warp::Apply("curlnoise", std::array{before, p});
        const auto       expected   = Grad(other, x, Vec({Constant(0), Constant(3)}));
        const auto       result     = AtomicBuffer("out", 4);
        const std::array values{AsUInt(actual), AsUInt(expected), advanced, RandU(Local(before))};
        for (unsigned j = 0; j < values.size(); ++j) {
            (void)AtomicExchange(result, UInt(j), values[j]);
        }
    });
    for (const auto& computer : computers) {
        std::array<std::uint32_t, 4> words{};
        const std::array             buffers{std::span<std::uint32_t>(words)};
        computer.Run(program, Dispatch{1, {}, {}, {}, {}, buffers});
        if (!words[0] || words[0] != words[1] || !words[2] || words[2] != words[3]) {
            throw std::runtime_error("Field seed or shared gradient mismatch");
        }
    }
}

/**
 * @brief Check one binary batch across all selected computers, with CPU first.
 * @param path Input and reference file produced by field-reference.py.
 * @param computers Execution contexts reused across all programs.
 * @param flat Select flat rather than shaped coordinate operands.
 * @throws std::runtime_error For malformed fixtures, wrong words or device divergence.
 */
void Replay(const char* path, std::span<const Computer> computers, bool flat) {
    /*
     * Single 16-word input row per lane for all independent programs.
     */
    std::ifstream file(path, std::ios::binary);
    const auto    header = ReadBlock(file, 3);
    const auto    lanes = header[1], seed = header[2];
    if (header[0] != 0x50465831u || lanes < 6 || lanes > 1000000) {
        throw std::runtime_error("Invalid field header");
    }
    const auto data = ReadBlock(file, lanes * kStride);
    const auto cdf  = std::bit_cast<std::array<std::uint32_t, kCdf.size()>>(kCdf);
    const auto run  = [&](std::string_view                  name,
                          unsigned                          axes,
                          unsigned                          width,
                          const std::vector<std::uint32_t>& expected) {
        /*
         * Only the angular samplers use transcendentals. Compare those with
         * host Warp math separately and expose every portable discrepancy.
         */
        const bool host = name == "angular.host", portable = name == "angular.portable";
        const auto label   = std::string(name) + (axes ? "." + std::to_string(axes) : "");
        const auto program = Kernel(
            [&] {
                const auto src   = Table("inputs");
                const auto words = axes ? Differentiate(name, axes, src, flat) : Draw(name, src);
                if (words.size() != width) {
                    throw std::logic_error("Wrong field result shape");
                }
                const auto trace = AtomicBuffer("out", width * lanes);
                for (unsigned j = 0; j < width; ++j) {
                    (void)AtomicExchange(trace, Tid() * UInt(width) + UInt(j), words[j]);
                }
            },
            host ? MathMode::WARP_CPU : MathMode::PORTABLE);
        std::vector<std::span<const std::uint32_t>> tables{data};
        if (name == "stream") {
            tables.emplace_back(cdf);
        }
        std::vector<std::uint32_t> anchor;
        for (const auto& computer : computers) {
            const auto& dev = computer.Target();
            if (host && dev.backend_ != Backend::CPU && dev.backend_ != Backend::CPU_JIT &&
                dev.backend_ != Backend::CPP_JIT_LLVM) {
                continue;
            }
            std::vector<std::uint32_t> actual(expected.size());
            for (std::size_t i = 0; i < actual.size(); ++i) {
                actual[i] = ~expected[i];
            }
            const std::array buffers{std::span(actual)};
            computer.Run(program, Dispatch{lanes, {}, {}, {}, tables, buffers});
            if (anchor.empty()) {
                anchor = actual;
            }

            /*
             * Portable angular values may differ from Warp libm. Random
             * states, gradients and CPU/device comparisons are exact gates.
             */
            unsigned              mismatch = 0, cpu = 0;
            std::vector<unsigned> counts(width);
            for (unsigned i = 0; i < actual.size(); ++i) {
                const unsigned column = i % width;
                const bool     state =
                    portable && (column == 1 || column == 4 || column == 7 || column == 11 ||
                                 column == 15 || column == 19 || column == 23);
                if (actual[i] != anchor[i] || (actual[i] != expected[i] && (!portable || state))) {
                    if (mismatch + cpu < 4) {
                        std::cerr << "Field mismatch " << Name(dev.backend_) << ' ' << label
                                  << " lane " << i / width << " column " << column << " observed "
                                  << actual[i] << " expected " << expected[i] << " CPU "
                                  << anchor[i] << '\n';
                    }
                    ++cpu;
                }
                if (actual[i] != expected[i]) {
                    ++mismatch;
                    ++counts[column];
                }
            }
            if (cpu) {
                throw std::runtime_error("Field comparison failed");
            }
            std::cout << "PARALLIX_FIELD," << Name(dev.backend_) << ',' << dev.index_ << ','
                      << label << ',' << lanes << ',' << seed << ',' << width << ',' << mismatch
                      << ',' << cpu;
            for (auto count : counts) {
                std::cout << ',' << count;
            }
            /*
             * Keep both audited batches replayable word for word. Larger
             * exploratory sweeps report counters to bound transcript size.
             */
            if (lanes <= 8193) {
                for (auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << '\n';
        }
    };
    run("stream", 0, 20, ReadBlock(file, 20 * lanes));
    for (unsigned n = 1; n <= 4; ++n) {
        run("noise", n, n + 2, ReadBlock(file, lanes * (n + 2)));
        run("pnoise", n, 2 * n + 2, ReadBlock(file, lanes * (2 * n + 2)));
        if (n >= 2) {
            const auto width = n + 4 + std::min(3u, n);
            run("curlnoise", n, width, ReadBlock(file, lanes * width));
        }
    }
    const auto angular = ReadBlock(file, lanes * 24);
    run("angular.host", 0, 24, angular);
    run("angular.portable", 0, 24, angular);
    if (file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Unexpected trailing field data");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Replay a Warp CPU fixture on the interpreter or all configured general devices.
 * @param argc Number of arguments including the executable.
 * @param argv Mode, fixture path and optional flat-coordinate selector.
 * @return Zero on success, one on error.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    std::ios::sync_with_stdio(false);
    try {
        const std::string_view mode = argc >= 2 ? argv[1] : "";
        if ((mode != "all" && mode != "cpu") || (argc != 3 && argc != 4) ||
            (argc == 4 && std::string_view(argv[3]) != "flat")) {
            throw std::invalid_argument("Expected cpu or all, then a fixture and optionally flat");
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
        CheckArguments(computers);
        Replay(argv[2], computers, argc == 4);
        std::cout << "Field checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
