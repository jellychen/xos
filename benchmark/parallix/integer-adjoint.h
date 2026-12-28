/**
 * @file integer-adjoint.h
 * @brief Check integer input gradients and mixed floating paths against Warp Tape.
 */

#ifndef BENCHMARK_PARALLIX_INTEGER_ADJOINT_H
#define BENCHMARK_PARALLIX_INTEGER_ADJOINT_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build the integer input-gradient probes in fixture order.
 * @return One graph per integer precision and component count.
 * @throws std::logic_error For a rejected operation or shape.
 */
[[nodiscard]] std::vector<Kernel> IntegerAdjointProbes();

/**
 * @brief Compare scalar, vector and mixed array adjoints to Warp CPU.
 * @param computer Selected execution device.
 * @throws std::runtime_error For missing samples or differing results.
 */
void TestIntegerAdjoints(const Computer& computer);

}  // namespace XOS::Parallix

#endif
