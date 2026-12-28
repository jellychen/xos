/**
 * @file dawn-light-tests.h
 * @brief Check WebGPU environment and direct specular lighting.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_DAWN_LIGHT_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_DAWN_LIGHT_TESTS_H

#if defined(NXR_RENDER_HAS_DAWN)
namespace XOS::Nerion {

class WebGpuRenderer;

namespace Test {

/**
 * @brief Compare a live glossy graph to atlas samples and flat lighting controls.
 * @param renderer Warm native WebGPU renderer, returned in display output mode.
 * @throws std::runtime_error For incorrect reflection, filtering or pipeline reuse.
 */
void CheckDawnLighting(WebGpuRenderer& renderer);

}

}
#endif

#endif
