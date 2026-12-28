/**
 * @file dense.cc
 * @brief Supply a portable scalar expansion for the dense tensor kernel.
 */

#include "dense.h"

#include "index.h"

#include <limits>
#include <stdexcept>

namespace XOS::Parallix {

/**
 * @brief Assign one output neuron of one sample to each logical lane.
 * @param inputs Positive feature count.
 * @param outputs Positive neuron count.
 * @param relu Rectify each final sum.
 * @return Frozen scalar instructions and their checked tensor layout.
 * @throws std::invalid_argument For a zero dimension or overflowing weight matrix.
 */
Kernel Dense(std::uint32_t inputs, std::uint32_t outputs, bool relu) {
    if (!inputs || !outputs ||
        std::uint64_t(inputs) * outputs > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("Invalid dense layer dimensions");
    }
    auto kernel   = Kernel([&] {
        const auto input   = Input("input");
        const auto weights = Input("weights");
        const auto bias    = Input("bias");
        const auto output  = Buffer("output");
        const auto lane    = Tid();
        const auto neuron  = lane % UInt(outputs);
        const auto row     = (lane / UInt(outputs)) * UInt(inputs);
        const auto base    = neuron * UInt(inputs);

        /*
         * Keep feature accumulation in a fixed order. A runtime loop
         * bounds graph size even for wide neural network layers.
         */
        const auto sum = Local(Constant(0));
        ForRange(UInt(inputs), [&](Value i) {
            sum.Set(sum.Get() + input[row + i] * weights[base + i]);
        });
        const auto result = sum.Get() + bias[neuron];
        output.Store(lane, relu ? Max(result, 0.0f) : result);
    });
    kernel.dense_ = DenseLayout{inputs, outputs, relu};
    return kernel;
}

}  // namespace XOS::Parallix
