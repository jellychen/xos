/**
 * @file trace-signal-tests.h
 * @brief Compare shared and independent path material programs on a selected device.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_TRACE_SIGNAL_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_TRACE_SIGNAL_TESTS_H

#include "../../components/nerion-render/tracer/trace-backend.h"

namespace XOS::Nerion::Test {

/**
 * @brief Verify joint path evaluation across image, object and incident ray changes.
 * @param backend Explicit backend for both the optimized render and its control.
 * @throws std::runtime_error On a missing program, incorrect dispatch or changed pixel.
 */
void CheckTraceSignals(TraceBackend backend);

}

#endif
