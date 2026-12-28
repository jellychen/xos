/**
 * @file portal-tests.h
 * @brief Verify portal transport with deterministic camera and shadow rays.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_PORTAL_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_PORTAL_TESTS_H

#include "../../components/nerion-render/tracer/trace-backend.h"

namespace XOS::Nerion::Test {

/**
 * @brief Check portal destinations, ray history, mixture weights and visibility.
 * @param backend Explicit CPU or GPU integrator used for every frame.
 * @throws std::runtime_error If transport or device selection differs from the expected result.
 */
void CheckPortalTransport(TraceBackend backend);

}  // namespace XOS::Nerion::Test

#endif
