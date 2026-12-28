/**
 * @file comparison.h
 * @brief Record deterministic device results for exact cross-platform checks.
 */

#ifndef BENCHMARK_PARALLIX_COMPARISON_H
#define BENCHMARK_PARALLIX_COMPARISON_H

#include <parallix/core/device.h>

#include <parallix/core/ir/value.h>

#include <cstdint>
#include <span>
#include <vector>
#include <string_view>

namespace XOS::Parallix {

/**
 * @brief Complete deterministic per-adapter word count for cross-workload replay.
 */
inline constexpr std::uint32_t kObservationCount = 937619;

namespace Exercised {

/**
 * @brief Close the previous group only after all of its numerical checks have completed.
 * @param name Next group, empty at the end of a device run.
 */
void Group(std::string_view name);

/**
 * @brief Track the successful named expansion inside its actual workload.
 * @param name Unqualified kernel operation name.
 * @param args Graph arguments.
 * @return The original result with no changes to the recorded graph.
 * @throws std::logic_error For a rejected expansion.
 */
[[nodiscard]] Value Apply(std::string_view name, std::span<const Value> args);

/**
 * @brief Track a successful aggregate or side effect in its actual workload.
 * @param name Unqualified kernel operation name.
 * @param args Graph arguments.
 * @return Flat components, empty for a side effect.
 * @throws std::logic_error For a rejected expansion.
 */
[[nodiscard]] std::vector<Value> ApplyComponents(
    std::string_view       name,
    std::span<const Value> args);

}  // namespace Exercised

/**
 * @brief Begin a deterministic bit stream for one device under test.
 * @param device Backend and adapter ordinal.
 * @throws std::logic_error If the first adapter is not CPU.
 */
void BeginComparison(const Device& device);

/**
 * @brief Preserve one deterministic word, including signs of zeros and NaN payloads.
 * @param label Operation or test group.
 * @param bits Raw result word.
 * @throws std::logic_error If observation order differs from the CPU.
 */
void ObserveWord(std::string_view label, std::uint32_t bits);

/**
 * @brief Record a float before applying any numerical tolerance.
 * @param label Operation or test group.
 * @param value Unmodified device result.
 * @throws std::logic_error If observation order differs from the CPU.
 */
void Observe(std::string_view label, float value);

/**
 * @brief Require a complete trace, even when every adapter omitted the same samples.
 * @throws std::runtime_error For a changed or incomplete observation count.
 */
void EndComparison();

/**
 * @brief Check all adapters after collecting complete diagnostics.
 * @return True when all observed results were bit-identical to the CPU.
 */
[[nodiscard]] bool ComparisonsPassed() noexcept;

}  // namespace XOS::Parallix

#endif
