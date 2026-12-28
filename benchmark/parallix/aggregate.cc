/**
 * @file aggregate.cc
 * @brief Compare generic shaped expressions and seeded pullbacks on every selected device.
 */

#include "shaped.h"

#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

/**
 * @brief Require the original removed-constructor diagnostic before any numerical comparison.
 * @throws std::runtime_error On successful recording or an unrelated error.
 */
void CheckConstructor() {
    try {
        (void)Kernel([] {
            const auto zero   = Constant(0);
            const auto axis   = Vec({zero, zero, zero});
            const auto quat   = Quat(zero, zero, zero, Constant(1));
            const auto matrix = Warp::Apply("matrix", std::array{axis, quat, axis});
            Buffer("output").Store(Tid(), matrix[0][0]);
        });
    } catch (const std::invalid_argument& error) {
        if (std::string_view(error.what()).find("removed in favor of `wp.transform_compose()`") !=
            std::string_view::npos) {
            return;
        }
    }
    throw std::runtime_error("Expected the removed Warp matrix constructor diagnostic");
}

/**
 * @brief Evaluate each typed call using separate input and reference storage.
 * @param path Fixture produced by the pinned original Warp compiler.
 * @param cpuOnly Restrict execution to the portable interpreter when true.
 * @throws std::runtime_error For malformed rows, changed bits or device failure.
 */
void Replay(const char* path, bool cpuOnly) {
    /*
     * CPU leads every trace. Include every other general-purpose adapter
     * reported by this build, keeping physical adapter indices distinct.
     */
    std::vector<Computer> computers;
    computers.emplace_back(Backend::CPU);
    if (!cpuOnly) {
        for (const auto& device : Devices()) {
            if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                computers.emplace_back(device);
            }
        }
    }

    /*
     * Validate program metadata in the same order as the independent
     * registration manifest. A generated stress row never replaces the
     * canonical raw trace used by the offline registration audit.
     */
    std::ifstream source(path);
    std::uint64_t errors = 0, words = 0;
    unsigned      count = 0, common = 0, key = 0;
    std::string   name, args;
    while (source >> name) {
        unsigned ordinal{}, lanes{}, seed{};
        char     result{};
        if (!(source >> ordinal >> args >> result >> lanes >> seed) ||
            (count && (lanes != common || seed != key))) {
            throw std::runtime_error("Inconsistent aggregate header");
        }
        common = lanes;
        key    = seed;
        ++count;
        const auto label = name + "." + std::to_string(ordinal);
        unsigned   inputs{}, forward{}, outputs{};
        const auto kernel = AggregateProgram(
            name, args == "-" ? "" : args, result, lanes, inputs, forward, outputs);
        std::vector<std::uint32_t> data(lanes * inputs), expected(lanes * outputs);
        for (unsigned row = 0; row < lanes; ++row) {
            for (auto& value : std::span(data).subspan(row * inputs, inputs)) {
                source >> value;
            }
            for (auto& value : std::span(expected).subspan(row * outputs, outputs)) {
                source >> value;
            }
            if (!source) {
                throw std::runtime_error("Truncated aggregate data for " + label);
            }
        }

        /*
         * Complement the expected data before each execution to detect a
         * missing write. Preserve every raw zero sign and NaN payload.
         */
        std::vector<std::uint32_t> actual(expected.size());
        const std::array           tables{std::span<const std::uint32_t>(data)};
        const std::array           buffers{std::span(actual)};
        const auto                 active = std::span(tables).first(inputs ? 1 : 0);
        for (const auto& computer : computers) {
            const auto& device  = computer.Target();
            const auto  backend = Name(device.backend_);
            std::ranges::transform(expected, actual.begin(), [](auto word) { return ~word; });
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, active, buffers, {}});
            unsigned mismatches = 0;
            for (std::size_t i = 0; i < actual.size(); ++i) {
                if (actual[i] == expected[i]) {
                    continue;
                }
                if (mismatches++ == 0) {
                    std::cerr << "Aggregate mismatch " << label << " " << backend << " lane "
                              << i / outputs << " column " << i % outputs
                              << (i % outputs < forward ? " primal" : " gradient") << " Warp 0x"
                              << std::hex << expected[i] << " actual 0x" << actual[i] << std::dec
                              << '\n';
                }
            }
            errors += mismatches;
            words += actual.size();
            std::cout << "PARALLIX_AGGREGATE," << backend << ',' << device.index_ << ',' << label
                      << ',' << args << ',' << result << ',' << lanes << ',' << seed << ','
                      << forward << ',' << outputs - forward << ',' << mismatches;
            if (lanes == 67 && seed == 3825571291u) {
                for (const auto word : actual) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (!source.eof() || count != 104 || errors) {
        throw std::runtime_error(
            "Aggregate comparison failed, programs=" + std::to_string(count) +
            " mismatches=" + std::to_string(errors));
    }
    std::cout << "Compared aggregate words " << words << '\n';
}
}
}  // namespace XOS::Parallix

/**
 * @brief Replay a Warp reference on the CPU or on all available general adapters.
 * @param argc Program name, device mode and fixture path.
 * @param argv Arguments borrowed through program exit.
 * @return Zero only after all requested comparisons succeed.
 */
int main(int argc, char** argv) {
    try {
        if (argc != 3 ||
            (std::string_view(argv[1]) != "cpu" && std::string_view(argv[1]) != "all")) {
            throw std::invalid_argument("Expected cpu|all and aggregate reference path");
        }
        XOS::Parallix::CheckConstructor();
        XOS::Parallix::Replay(argv[2], std::string_view(argv[1]) == "cpu");
        std::cout << "Aggregate checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
