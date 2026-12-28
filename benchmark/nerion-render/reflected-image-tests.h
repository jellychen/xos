/**
 * @file reflected-image-tests.h
 * @brief Verify dependent texture reads along reflected camera paths.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_REFLECTED_IMAGE_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_REFLECTED_IMAGE_TESTS_H

#include "../../components/nerion-render/tracer/trace-backend.h"

namespace XOS::Nerion::Test {

/**
 * @brief Check path depth, dependent image lookups and animated material snapshots.
 * @param backend Explicit path tracing device for the complete sequence.
 * @throws std::runtime_error If the device, coverage or linear radiance is incorrect.
 */
void CheckReflectedImages(TraceBackend backend);

}

#endif
