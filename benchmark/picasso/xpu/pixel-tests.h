/**
 * @file pixel-tests.h
 * @brief Common backend pixel and ordering regressions.
 */

#ifndef XOS_BENCHMARK_PICASSO_XPU_PIXEL_TESTS_H
#define XOS_BENCHMARK_PICASSO_XPU_PIXEL_TESTS_H

#include "../../../components/picasso/xpu/backend/host-context.h"

namespace XOS::Picasso::Benchmark {

/**
 * @brief Run the shared suite on a supplied context or an automatic device.
 * @param host Native objects borrowed through the test.
 * @throws std::runtime_error On initialization failure or a pixel mismatch.
 */
void CheckDevice(const Xpu::HostContext& host);

}

#endif
