/**
 * @file shaped.h
 * @brief Check matrix, vector and spatial programs and their derivatives.
 */

#ifndef BENCHMARK_PARALLIX_SHAPED_H
#define BENCHMARK_PARALLIX_SHAPED_H

#include <parallix/core/computer.h>

#include <functional>
#include <string_view>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Build one generic FP32 program including all weighted input gradients.
 * @param name Unqualified Warp operation name.
 * @param args Ordered operand kinds from the typed fixture.
 * @param result Declared result kind.
 * @param lanes Row count in the verified input range.
 * @param inputs Receives the total input width, including the cotangent.
 * @param forward Receives the number of primal output words.
 * @param outputs Receives the total output width, including all gradients.
 * @return Recorded program suitable for any general device.
 * @throws std::logic_error For an invalid type, arity, count or operation.
 */
[[nodiscard]] Kernel AggregateProgram(
    std::string_view name,
    std::string_view args,
    char             result,
    unsigned         lanes,
    unsigned&        inputs,
    unsigned&        forward,
    unsigned&        outputs);

/**
 * @brief Build fixed and random probes from the same typed operations.
 * @param lanes Independent rows of input for each kernel.
 * @param visit Consumer of the graph, label, input width, forward width and total output width.
 * @throws std::logic_error For an invalid graph or operation.
 */
void VisitShaped(
    unsigned                                                                           lanes,
    const std::function<void(Kernel, std::string_view, unsigned, unsigned, unsigned)>& visit);

/**
 * @brief Exercise the same quaternion and pose expressions at all three precisions.
 * @param lanes Independent threads per expression, from 20 to 65536.
 * @param visit Consumer of graph, precision, operation, input kinds, output kind and word counts.
 * @throws std::logic_error For an invalid lane count, shape or operation.
 */
void VisitRigidPrecision(
    unsigned        lanes,
    const std::function<void(
        Kernel,
        unsigned,
        std::string_view,
        std::string_view,
        char,
        unsigned,
        unsigned,
        unsigned)>& visit);

/**
 * @brief Build shaped overloads for source and binary verification.
 * @return Kernels in the exact order of the Warp reference file.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> ShapedProbes();

/**
 * @brief Verify shaped outputs and all input adjoints on the selected adapter.
 * @param computer Selected device.
 * @throws std::runtime_error For a malformed fixture or differing result.
 */
void TestShaped(const Computer& computer);

}  // namespace XOS::Parallix

#endif
