/**
 * @file presence.cc
 * @brief Compare array conditions and both branch gradients against Warp CPU.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/array.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/nodes/vector.h>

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
 * @brief Select two independently seeded branches with an array as predicate.
 * @param lanes Number of logical threads, including a partial last group.
 * @param count Scalar components per branch.
 * @return A graph that reports negation, output and both gradients.
 * @throws std::logic_error For invalid operand shapes or recording scope.
 */
Kernel Probe(unsigned lanes, unsigned count) {
    return Kernel([&] {
        /*
         * The same compiled graph accepts both null and live arrays.
         * Only the branch values and upstream weight need a data load.
         */
        const auto condition = Input("condition");
        const auto table     = Table("input");
        const auto width     = 3 * count + 1;
        const auto output    = AtomicBuffer("output", lanes * width);
        const auto index     = Tid() * UInt(width);
        const auto read      = [&](unsigned i) {
            return AsFloat(ReadWord(table, Tid() * UInt(width - 1) + UInt(i)));
        };
        const auto branch = [&](unsigned i) {
            return count == 1 ? read(i) : Vec({read(i), read(i + 1), read(i + 2)});
        };
        const auto x = branch(0), y = branch(count);
        const auto missing   = Warp::Apply("unot", std::array{condition});
        const auto result    = Warp::Apply("where", std::array{condition, x, y});
        const auto gradients = Gradients(result, std::array{x, y}, branch(count * 2));
        (void)AtomicExchange(output, index, Select(missing, UInt(1), UInt(0)));

        /*
         * Use independent words for inactive components so a stale write
         * cannot pass as a zero cotangent.
         */
        unsigned field = 1;
        for (auto value : {result, gradients.at(0), gradients.at(1)}) {
            for (unsigned i = 0; i < count; ++i) {
                const auto part = count == 1 ? value : value[i];
                (void)AtomicExchange(output, index + UInt(field++), AsUInt(part));
            }
        }
    });
}

/**
 * @brief Reject non-array objects and malformed scalar predicates.
 * @throws std::runtime_error If an invalid expression builds successfully.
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
        throw std::runtime_error("Invalid condition accepted");
    };
    reject([] { (void)!Value{}; });
    reject([] { (void)!Constant(1); });
    reject([] { (void)!Vec(3, Constant(1)); });
    reject([] { (void)Select(Input("condition"), UInt(0), Constant(1)); });
}

/**
 * @brief Rebind a single graph to different views without recompiling the predicate.
 * @param computer Target for direct C++ predicates and aliases.
 * @throws std::runtime_error For a presence or logical size mismatch.
 */
void CheckViews(const Computer& computer) {
    const auto kernel = Kernel([] {
        const auto input  = Input("source");
        const auto output = Buffer("result");
        const auto alias  = Array(input, {1});
        const auto local  = Empty({1});
        const auto yes = Constant(1), no = Constant(0);
        const auto result = Select(input, yes, no) + Select(!alias, no, yes) +
                            Select(local, yes, no) + Select(Size(input) < UInt(1), no, yes);
        output.Store(Tid(), result);
    });

    /*
     * The middle view has a real base address despite its zero size.
     * Repeating the first input catches stale descriptor storage.
     */
    std::array<float, 4> data{};
    std::array<float, 3> result{};
    const View           absent(std::span<float>{});
    const View           full(data);
    for (const auto& input : {absent, full.Slice(0, 1, 0), full, absent}) {
        const std::array views{input, View(result)};
        result.fill(-1);
        computer.Run(kernel, Dispatch{3, {}, {}, {}, {}, {}, views});
        const auto expected = input.Size() ? 4.f : input.Storage().data() ? 3.f : 1.f;
        if (!std::ranges::all_of(result, [&](float x) { return x == expected; })) {
            throw std::runtime_error("Changed array presence on rebind");
        }
    }

    /*
     * A native allocation can have no CPU mapping. Keep all three
     * submissions on the same device until explicitly fetching results.
     */
    const auto storage = computer.Zeros(4);
    const auto empty   = computer.Zeros(0);
    const auto first = computer.Zeros(3), second = computer.Zeros(3), third = computer.Zeros(3);
    const auto before = computer.ArrayTransfers();
    computer.Run(kernel, {empty, first});
    computer.Run(kernel, {storage.Slice(0, 1, 0), second});
    computer.Run(kernel, {storage, third});
    const auto after = computer.ArrayTransfers();
    if (before.uploaded_bytes_ != after.uploaded_bytes_ ||
        before.downloaded_bytes_ != after.downloaded_bytes_ ||
        first.Get() != std::vector<float>(3, 1.f) || second.Get() != std::vector<float>(3, 3.f) ||
        third.Get() != std::vector<float>(3, 4.f)) {
        throw std::runtime_error("Resident array presence or transfer count changed");
    }
}

/**
 * @brief Create the same rank and storage state as the Warp condition.
 * @param name Reference program identifier in fixture order.
 * @param data Storage retained until the dispatch completes.
 * @return An input view borrowing the provided array or a null span.
 */
View Condition(std::string_view name, std::array<float, 24>& data) {
    if (name == "absent") {
        return View(std::span<float>{});
    }
    if (name == "empty") {
        return View(std::span<float>{}, {0, 3});
    }
    if (name == "borrowed") {
        return View(std::span(data).first(0), {2, 0});
    }
    if (name == "zeros") {
        return View(data, {2, 3, 4});
    }
    data.fill(1);
    return View(data, {2, 1, 3, 4});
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
            throw std::runtime_error("Invalid presence reference word");
        }
        word = static_cast<std::uint32_t>(value);
    }
    return values;
}

/**
 * @brief Replay all programs in fixture order and compare every raw word.
 * @param stream Data from presence-reference.py.
 * @param devices Ordered execution targets.
 * @throws std::runtime_error For incomplete fixtures, failed dispatches or changed results.
 */
void Replay(std::istream& stream, std::span<const Computer> devices) {
    unsigned lanes = 0, seed = 0;
    if (!(stream >> lanes >> seed) || lanes < 513 || lanes > 1000000) {
        throw std::runtime_error("Invalid presence batch");
    }
    /*
     * Each row adds a negated presence flag to the selected value
     * and the gradients of its two possible sources.
     */
    constexpr std::array kNames{"absent", "empty", "borrowed", "zeros", "dense"};
    constexpr std::array kWidths{4u, 10u, 4u, 10u, 4u};
    const std::array     kernels{Probe(lanes, 1), Probe(lanes, 3)};
    unsigned             total = 0;
    for (std::size_t test = 0; test < kNames.size(); ++test) {
        std::string name;
        if (!(stream >> name) || name != kNames[test]) {
            throw std::runtime_error("Unexpected presence program");
        }
        const auto            width    = kWidths[test];
        const auto            input    = Words(stream, lanes * (width - 1));
        const auto            expected = Words(stream, lanes * width);
        const auto&           kernel   = kernels[width == 4 ? 0 : 1];
        std::array<float, 24> data{};
        const std::array      views{Condition(name, data)};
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
            computer.Run(kernel, Dispatch{lanes, {}, {}, {}, tables, buffers, views});
            unsigned errors = 0;
            for (std::size_t i = 0; i < output.size(); ++i) {
                if (output[i] != expected[i] && ++errors <= 10) {
                    std::cerr << name << " " << Name(device.backend_) << " row " << i / width
                              << " field " << i % width << " expected " << expected[i] << " actual "
                              << output[i] << '\n';
                }
            }
            total += errors;
            std::cout << "PARALLIX_PRESENCE," << Name(device.backend_) << ',' << device.index_
                      << ',' << name << ',' << lanes << ',' << seed << ',' << output.size() << ','
                      << errors;
            if (lanes == 513 && seed == 937251) {
                for (auto word : output) {
                    std::cout << ',' << word;
                }
            }
            std::cout << std::endl;
        }
    }
    if (total || (stream >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Presence comparison failed");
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
        std::ifstream input(argc == 3 ? argv[2] : "benchmark/parallix/presence-reference.txt");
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
        for (const auto& computer : devices) {
            CheckViews(computer);
        }
        Replay(input, devices);
        std::cout << "Presence checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 1;
    }
}
