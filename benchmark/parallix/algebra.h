/**
 * @file algebra.h
 * @brief Verify component bindings against NVIDIA Warp math results.
 */

#ifndef BENCHMARK_PARALLIX_ALGEBRA_H
#define BENCHMARK_PARALLIX_ALGEBRA_H

#include <parallix/core/computer.h>
#include <parallix/core/ir/kernel.h>

#include <span>
#include <string>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief One typed operation flattened to scalar inputs and outputs.
 */
struct AlgebraCase {
    /**
     * @brief Warp operation name.
     */
    std::string name_;
    /**
     * @brief Packed input components.
     */
    std::vector<float> inputs_;
    /**
     * @brief Packed Warp results.
     */
    std::vector<float> expected_;
};

/**
 * @brief Load the independent Warp fixtures once.
 * @return Borrowed immutable algebra cases.
 * @throws std::runtime_error For an incomplete fixture.
 */
[[nodiscard]] std::span<const AlgebraCase> AlgebraCases();

/**
 * @brief Record one graph covering all sampled algebra names.
 * @return Kernel reading packed runtime operands.
 * @throws std::logic_error For an invalid graph or result width.
 */
[[nodiscard]] Kernel Algebra();

/**
 * @brief Check all output components against Warp on the selected device.
 * @param computer Selected backend.
 * @throws std::runtime_error For unexpected results.
 */
void TestAlgebra(const Computer& computer);

}  // namespace XOS::Parallix

#endif
