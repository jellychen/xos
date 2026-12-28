/**
 * @file ir-stress.cc
 * @brief Differentially test the common optimizer without a device or a shader compiler.
 */

#include <parallix/core/ir/opt/optimize.h>

#include <array>
#include <bit>
#include <chrono>
#include <future>
#include <iostream>
#include <random>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Evaluate one unsigned operation using the interpreter contract.
 * @param op Instruction kind.
 * @param a Left operand.
 * @param b Right operand.
 * @return Raw result word.
 */
std::uint32_t Word(Op op, std::uint32_t a, std::uint32_t b) {
    switch (op) {
    case Op::ADD:     return a + b;
    case Op::SUB:     return a - b;
    case Op::MUL:     return a * b;
    case Op::DIV:     return b ? a / b : 0;
    case Op::REM:     return b ? a % b : 0;
    case Op::SHL:     return a << (b % 32);
    case Op::SHR:     return a >> (b % 32);
    case Op::BIT_AND: return a & b;
    case Op::BIT_OR:  return a | b;
    case Op::BIT_XOR: return a ^ b;
    default:          throw std::runtime_error("Invalid word operation");
    }
}

/**
 * @brief Compare one graph before and after optimization, preserving the loaded bits.
 * @param nodes Arithmetic and one final write.
 * @param lane Dynamic input word.
 * @return Raw observable output.
 */
std::uint32_t Execute(const std::vector<Node>& nodes, std::uint32_t lane) {
    thread_local std::vector<std::uint32_t> values;
    values.resize(nodes.size());
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& node = nodes[i];
        const auto& args = node.inputs_;
        switch (node.op_) {
        case Op::BUFFER:   break;
        case Op::TID:      values[i] = lane; break;
        case Op::LITERAL:
        case Op::UINT:     values[i] = static_cast<std::uint32_t>(node.data_); break;
        case Op::AS_FLOAT: values[i] = values.at(args.at(0)); break;
        case Op::STORE:    return values.at(args.at(2));
        default:           {
            const auto a = values.at(args.at(0));
            const auto b = values.at(args.at(1));
            if (node.type_ == "u32") {
                values[i] = Word(node.op_, a, b);
                break;
            }
            const float x = std::bit_cast<float>(a), y = std::bit_cast<float>(b);
            float       result;
            switch (node.op_) {
            case Op::ADD: result = x + y; break;
            case Op::SUB: result = x - y; break;
            case Op::MUL: result = x * y; break;
            case Op::DIV: result = x / y; break;
            default:      throw std::runtime_error("Invalid float operation");
            }
            values[i] = std::bit_cast<std::uint32_t>(result);
            break;
        }
        }
    }
    throw std::runtime_error("Missing store");
}

/**
 * @brief Exercise dynamic index expressions, exact constants, dead code and pooled scratch storage.
 * @param seed Reproducible per-worker random stream.
 * @return Number of eliminated instructions.
 */
std::size_t Stress(unsigned seed) {
    std::mt19937         random(seed);
    constexpr std::array ops{
        Op::ADD,
        Op::SUB,
        Op::MUL,
        Op::DIV,
        Op::REM,
        Op::BIT_AND,
        Op::BIT_OR,
        Op::BIT_XOR,
        Op::SHL,
        Op::SHR};
    std::vector<Node> nodes;
    std::size_t       saved = 0;
    /*
     * Exercise both sides of the pool limit and each tail alignment.
     * No repeated binding can be elided as a pure expression.
     */
    for (std::size_t n = 21845; n < 21854; ++n) {
        nodes.assign(n, Node{Op::BUFFER, "buffer<f32>", {}});
        Detail::Optimize(nodes);
        if (nodes.size() != n) {
            throw std::runtime_error("Lost a binding at the arena size boundary");
        }
    }
    for (unsigned sample = 0; sample < 250000; ++sample) {
        nodes.clear();
        nodes.push_back({Op::BUFFER, "buffer<f32>", {}});
        nodes.push_back({Op::TID, "u32", {}});
        std::size_t value = 1;
        if (sample % 2) {
            const auto depth = sample % 8191 == 0 ? 5000u : 1u + random() % 16;
            for (unsigned j = 0; j < depth; ++j) {
                const std::uint32_t word = random();
                const std::array    choices{word, 0u, 1u, ~0u, 1u << (word % 32)};
                const auto          right = nodes.size();
                nodes.push_back({Op::UINT, "u32", {}, choices[random() % choices.size()]});
                const auto other = random() % 3 ? right : 1 + random() % right;
                nodes.push_back({
                    ops[random() % ops.size()], "u32", {value, other}
                });
                if (random() % 5) {
                    value = nodes.size() - 1;
                }
            }
            nodes.push_back({Op::AS_FLOAT, "f32", {value}});
        } else {
            for (unsigned j = 0; j < 2; ++j) {
                const std::uint32_t bits = random();
                const std::array    choices{
                    bits % 0x7f800000u,
                    bits & 0xff000000u,
                    std::bit_cast<std::uint32_t>(float(int(bits % 257) - 128)),
                    0x80000000u,
                    0x7f7fffffu};
                nodes.push_back({Op::LITERAL, "f32", {}, choices[random() % choices.size()]});
            }
            nodes.push_back({
                ops[random() % 4], "f32", {2, 3}
            });
        }
        value = nodes.size() - 1;
        nodes.push_back({
            Op::STORE, "void", {0, 1, value}
        });
        const std::uint32_t lane     = random();
        const auto          expected = Execute(nodes, lane);
        const auto          count    = nodes.size();
        Detail::Optimize(nodes);
        if (Execute(nodes, lane) != expected) {
            throw std::runtime_error(
                "Optimizer mismatch for seed " + std::to_string(seed) + " sample " +
                std::to_string(sample));
        }
        saved += count - nodes.size();
    }
    return saved;
}

}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Run one million independent comparisons across four compiler workers.
 * @return Zero if every result matched bitwise.
 */
int main() {
    const auto                              start = std::chrono::steady_clock::now();
    std::array<std::future<std::size_t>, 4> workers;
    for (unsigned i = 0; i < workers.size(); ++i) {
        workers[i] = std::async(std::launch::async, XOS::Parallix::Stress, 0x517000u + i);
    }
    std::size_t saved = 0;
    for (auto& worker : workers) {
        saved += worker.get();
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::cout << "IR differential checks passed 1000000, removed " << saved << " instructions in "
              << elapsed.count() << " s\n";
}
