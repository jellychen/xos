/**
 * @file algebra.cc
 * @brief Verify component bindings against NVIDIA Warp math results.
 */

#include "algebra.h"
#include "comparison.h"

#include <parallix/core/nodes/gradient.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/nodes/index.h>

#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Load the independent Warp fixtures once.
 * @return Borrowed immutable algebra cases.
 * @throws std::runtime_error For an incomplete fixture.
 */
std::span<const AlgebraCase> AlgebraCases() {
    static const auto kCases = [] {
        std::ifstream            input("benchmark/parallix/algebra-reference.txt");
        std::vector<AlgebraCase> cases;
        const auto               read = [&] {
            std::size_t count = 0;
            if (!(input >> count) || count > 36) {
                throw std::runtime_error("Invalid algebra fixture width");
            }
            std::vector<float> values(count);
            for (auto& value : values) {
                if (!(input >> value)) {
                    throw std::runtime_error("Truncated algebra fixture");
                }
            }
            return values;
        };
        std::string name;
        while (input >> name) {
            cases.push_back({name, read(), read()});
        }
        if (cases.empty() || !input.eof()) {
            throw std::runtime_error("Missing algebra reference");
        }
        return cases;
    }();
    return kCases;
}

/**
 * @brief Record one graph covering all sampled algebra names.
 * @return Kernel reading packed runtime operands.
 * @throws std::logic_error For an invalid graph or result width.
 */
Kernel Algebra() {
    return Kernel([] {
        const auto input  = Table("operands");
        const auto output = Buffer("components");
        const auto i      = Tid();
        /*
         * Adjacent fixtures of one signature share a single expression.
         * Each lane writes exactly one component of its selected row.
         */
        auto          cases = AlgebraCases();
        std::uint32_t index = 0, column = 0;
        while (!cases.empty()) {
            const auto& sample = cases.front();
            const auto& name   = sample.name_;
            const auto  width  = static_cast<std::uint32_t>(sample.expected_.size());
            const auto  stride = static_cast<std::uint32_t>(sample.inputs_.size());
            if (!width) {
                throw std::logic_error("Missing algebra results");
            }
            std::uint32_t rows = 1;
            while (rows < cases.size() && cases[rows].name_ == name &&
                   cases[rows].inputs_.size() == stride && cases[rows].expected_.size() == width &&
                   name != "identity") {
                ++rows;
            }
            const auto lane = i - UInt(column);
            If(lane < UInt(rows * width), [&] {
                const auto         base = UInt(index) + (lane / UInt(width)) * UInt(stride);
                std::vector<Value> args;
                for (std::uint32_t j = 0; j < stride; ++j) {
                    if (name == "identity") {
                        args.push_back(UInt(static_cast<std::uint32_t>(sample.inputs_[j])));
                        continue;
                    }
                    const auto x = AsFloat(ReadWord(input, base + UInt(j)));
                    const bool axis =
                        (name == "quat_from_euler" || name == "quat_to_euler") && j >= stride - 3;
                    args.push_back(axis ? ToUInt(x) : x);
                }
                auto values = Exercised::ApplyComponents(name, args);
                if (name.starts_with("erf")) {
                    const auto slope = Grad(values.front(), args.front());
                    values.push_back(slope);
                }
                if (values.size() != width) {
                    throw std::logic_error("Wrong algebra width " + name);
                }
                auto       result    = values.front();
                const auto component = lane % UInt(width);
                for (std::uint32_t j = 1; j < width; ++j) {
                    result = Select(component < UInt(j), result, values[j]);
                }
                output.Store(i, name == "argmin" || name == "argmax" ? Float(result) : result);
            });
            index += stride * rows;
            column += width * rows;
            cases = cases.subspan(rows);
        }
    });
}

/**
 * @brief Check all output components against Warp on the selected device.
 * @param computer Selected backend.
 * @throws std::runtime_error For unexpected results.
 */
void TestAlgebra(const Computer& computer) {
    std::vector<std::uint32_t> words;
    std::size_t                count = 0;
    for (const auto& sample : AlgebraCases()) {
        for (float x : sample.inputs_) {
            words.push_back(std::bit_cast<std::uint32_t>(x));
        }
        count += sample.expected_.size();
    }
    std::vector<float> output(count);
    computer.Run(Algebra(), {output}, {}, {words});
    std::size_t index = 0;
    for (const auto& sample : AlgebraCases()) {
        for (float expected : sample.expected_) {
            const auto actual = output.at(index++);
            Observe(sample.name_, actual);
            /*
             * Relative error protects very small tail probabilities and
             * the large inverse slopes from permissive absolute tolerances.
             */
            const auto tolerance = sample.name_.starts_with("erf")
                                       ? 3.0e-5f * std::abs(expected)
                                       : 0.0002f * (1.0f + std::abs(expected));
            if (!(std::abs(actual - expected) <= tolerance)) {
                throw std::runtime_error(
                    sample.name_ + " mismatch " + std::to_string(actual) + " vs " +
                    std::to_string(expected));
            }
        }
    }
}

}  // namespace XOS::Parallix
