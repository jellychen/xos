/**
 * @file dense.h
 * @brief Record a batched fully connected layer with optional rectification.
 */

#ifndef PARALLIX_CORE_NODES_DENSE_H
#define PARALLIX_CORE_NODES_DENSE_H

#include "../ir/kernel.h"

namespace XOS::Parallix {

/**
 * @brief Compute X times transposed W plus bias for each input row.
 * @param inputs Positive number of features per sample.
 * @param outputs Positive number of neurons.
 * @param relu Apply max(0, value) after summation.
 * @return Kernel binding input, weights, bias and output views in this order.
 * @throws std::invalid_argument For empty or unaddressable dimensions.
 * @details Use computer.Run(Dense(3, 2), {View(x), View(w), View(b), View(y)}).
 *          Flatten weights in neuron-major order and samples in row-major order.
 */
[[nodiscard]] Kernel Dense(std::uint32_t inputs, std::uint32_t outputs, bool relu = false);

}  // namespace XOS::Parallix

#endif
