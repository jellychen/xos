/**
 * @file constant.cc
 * @brief Compare seeded type-only constructors and a live scalar control against Warp Tape.
 */

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>
#include <parallix/core/ir/builder.h>
#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/linear.h>
#include <parallix/core/nodes/index.h>
#include <parallix/core/nodes/warp.h>

#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Keep the constructor as one shaped handle for differentiation and projection.
 * @param name Registered operation.
 * @param n Component count.
 * @param options Shared optimization policy.
 * @return Recorded node program.
 * @throws std::logic_error For a changed shape or an unexpected derivative.
 */
Kernel Nodes(const std::string& name, unsigned n, KernelOptions options) {
    return Kernel(
        [&] {
            const auto         input = Input("input"), output = Buffer("output"), i = Tid();
            const auto         base = i * UInt(n + 2);
            const auto         x    = input[base];
            std::vector<Value> weights;
            for (unsigned j = 1; j <= n; ++j) {
                weights.push_back(input[base + UInt(j)]);
            }
            const auto control = input[base + UInt(n + 1)];
            const auto value   = Warp::Apply(name, {});
            const auto seed    = Warp::Apply(name, weights);
            if (!Gradients(value, {}, seed).empty()) {
                throw std::logic_error("Unexpected constructor operand");
            }
            const auto square = x * x;
            auto       fields = Components(value);
            fields.push_back(square);
            fields.push_back(Grad(value, x, seed));
            fields.push_back(Grad(square, x, control));
            const auto start = i * UInt(n + 3);
            for (unsigned j = 0; j < fields.size(); ++j) {
                output.Store(start + UInt(j), fields[j]);
            }
        },
        options);
}

/**
 * @brief Assemble the equivalent expression with direct IR edges.
 * @param name Registered operation.
 * @param n Component count.
 * @param options Shared optimization policy.
 * @return Compiled instruction list.
 * @throws std::logic_error For an invalid instruction or an unexpected projection.
 */
Kernel Direct(const std::string& name, unsigned n, KernelOptions options) {
    IR::Builder g;
    const auto  input = g.Add({Op::INPUT, {}, "input"}), output = g.Add({Op::BUFFER, {}, "output"});
    const auto  i      = g.Add({Op::TID});
    const auto  binary = [&](Op op, IR::Id a, IR::Id b) {
        return g.Add({
            op, {a, b}
        });
    };
    const auto          base = binary(Op::MUL, i, g.UInt(n + 2));
    const auto          x    = binary(Op::LOAD, input, base);
    std::vector<IR::Id> weights;
    for (unsigned j = 1; j <= n; ++j) {
        weights.push_back(binary(Op::LOAD, input, binary(Op::ADD, base, g.UInt(j))));
    }
    const auto control = binary(Op::LOAD, input, binary(Op::ADD, base, g.UInt(n + 1)));
    const auto value = g.Call(name, {}), seed = g.Call(name, weights);
    if (!g.Gradients(value, {}, seed).empty()) {
        throw std::logic_error("Unexpected IR derivative projection");
    }
    const auto square = binary(Op::MUL, x, x);
    auto       fields = g.Components(value, n);
    fields.push_back(square);
    fields.push_back(g.Gradients(value, std::array{x}, seed).front());
    fields.push_back(g.Gradients(square, std::array{x}, control).front());
    const auto start = binary(Op::MUL, i, g.UInt(n + 3));
    for (unsigned j = 0; j < fields.size(); ++j) {
        g.Add({
            Op::STORE, {output, binary(Op::ADD, start, g.UInt(j)), fields[j]}
        });
    }
    return g.Compile(options);
}

/**
 * @brief Require malformed empty pullbacks and projections to fail before execution.
 * @throws std::runtime_error For an accepted invalid graph.
 */
void Contracts() {
    const auto reject = [](const auto& record) {
        try {
            IR::Builder g;
            const auto  q = g.Call("quaternion", {});
            record(g, q);
            const auto out = g.Add({Op::BUFFER, {}, "out"});
            g.Add({
                Op::STORE, {out, g.Add({Op::TID}), g.Float(1)}
            });
            (void)g.Compile();
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Invalid constructor graph");
    };
    reject([](auto& g, auto q) { (void)g.Components(q, 3); });
    reject([](auto& g, auto q) { (void)g.Components(q, 0); });
    reject([](auto& g, auto) { (void)g.Components(g.Float(1), 1); });
    reject([](auto& g, auto q) { (void)g.Gradients(q, {}); });
    reject([](auto& g, auto q) { (void)g.Gradients(q, {}, g.Call("spatial_vector", {})); });
    reject([](auto& g, auto q) { (void)g.Gradients(q, {}, UINT32_MAX); });
    reject([](auto& g, auto) { (void)g.Gradients(g.Float(1), {}, g.UInt(1)); });
}

/**
 * @brief Compare all primals and both input derivatives in every configuration.
 * @param source Raw Warp fixtures in registration order.
 * @param devices CPU-first execution list.
 * @throws std::runtime_error For malformed input, unequal graphs or numerical differences.
 */
void Replay(std::istream& source, std::span<const Computer> devices) {
    unsigned common = 0;
    for (unsigned n : {4u, 6u}) {
        std::string name;
        unsigned    lanes{};
        if (!(source >> name >> lanes) || name != (n == 4 ? "quaternion" : "spatial_vector") ||
            lanes < 4 || lanes > 65536 || (common && common != lanes)) {
            throw std::runtime_error("Invalid constant header");
        }
        common = lanes;
        std::vector<float>         data(lanes * (n + 2)), actual(lanes * (n + 3));
        std::vector<std::uint32_t> expected(actual.size());
        for (unsigned row = 0; row < lanes; ++row) {
            for (auto& x : std::span(data).subspan(row * (n + 2), n + 2)) {
                std::uint32_t bits{};
                source >> bits;
                x = std::bit_cast<float>(bits);
            }
            for (auto& word : std::span(expected).subspan(row * (n + 3), n + 3)) {
                source >> word;
            }
            if (!source) {
                throw std::runtime_error("Incomplete constant fixture");
            }
        }
        for (bool optimize : {true, false}) {
            const KernelOptions options{.optimize_ = optimize};
            const auto          nodes = Nodes(name, n, options), direct = Direct(name, n, options);
            if (!std::ranges::equal(nodes.Nodes(), direct.Nodes())) {
                throw std::runtime_error("Unequal constructor graphs");
            }
            for (bool ir : {false, true}) {
                for (const auto& device : devices) {
                    std::ranges::transform(expected, actual.begin(), [](auto word) {
                        return std::bit_cast<float>(~word);
                    });
                    const std::array views{View(data), View(actual)};
                    device.Run(ir ? direct : nodes, Dispatch{lanes, {}, {}, {}, {}, {}, views});
                    const auto& target = device.Target();
                    const auto  label =
                        name + (optimize ? ".optimized" : ".raw") + (ir ? ".ir" : ".nodes");
                    std::cout << "PARALLIX_CONSTANT," << Name(target.backend_) << ','
                              << target.index_ << ',' << label << ',' << lanes;
                    for (std::size_t j = 0; j < actual.size(); ++j) {
                        const auto word = std::bit_cast<std::uint32_t>(actual[j]);
                        if (expected[j] != word) {
                            throw std::runtime_error(
                                "Constant mismatch " + label + " word " + std::to_string(j));
                        }
                        if (lanes == 37) {
                            std::cout << ',' << word;
                        }
                    }
                    std::cout << std::endl;
                }
            }
        }
    }
    if ((source >> std::ws).peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Trailing constant fixture");
    }
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run the fixed reference or a larger generated workload.
 * @param argc Argument count.
 * @param argv Optional cpu or all mode and fixture path.
 * @return Zero only after both registrations pass.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        Contracts();
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "all" && mode != "cpu")) {
            throw std::invalid_argument("Expected cpu or all and an optional fixture");
        }
        std::vector<Computer> devices;
        devices.emplace_back(Backend::CPU);
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    devices.emplace_back(device);
                }
            }
        }
        std::ifstream source(argc > 2 ? argv[2] : "benchmark/parallix/constant-reference.txt");
        Replay(source, devices);
        std::cout << "Constant checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Constant comparison failed " << e.what() << '\n';
        return 1;
    }
}
