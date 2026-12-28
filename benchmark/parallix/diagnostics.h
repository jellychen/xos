/**
 * @file diagnostics.h
 * @brief Verify observable kernel messages, ordering and bounded log storage.
 */

#ifndef BENCHMARK_PARALLIX_DIAGNOSTICS_H
#define BENCHMARK_PARALLIX_DIAGNOSTICS_H

#include <parallix/core/computer.h>
#include <parallix/core/dispatch.h>

#include <set>

namespace XOS::Parallix {

/**
 * @brief Record a guarded breakpoint with an inactive partial workgroup.
 * @param names Optional inventory of exercised Warp names.
 * @return Kernel requiring real debugger support at execution.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] Kernel BreakpointProbe(std::set<std::string_view>* names = nullptr);

/**
 * @brief Record output, graph ordering, tail masking and overflow probes.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph for each diagnostic test.
 * @throws std::logic_error For invalid graph operations.
 */
[[nodiscard]] std::vector<Kernel> DiagnosticProbes(std::set<std::string_view>* names = nullptr);

/**
 * @brief Compare a Warp transcript and check parallel delivery and replay.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestDiagnostics(const Computer& computer);

}  // namespace XOS::Parallix

#endif
