/**
 * @file capture-prefilter.h
 * @brief Select the D3D12 cubemap filter stage for a captured environment.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_CAPTURE_PREFILTER_H

#include "shader/capture-prefilter-kernel.h"
#include "shader/capture-prefilter.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Prepare the D3D12 fragment stage for the fullscreen pass.
 * @param convolution Integrate roughness when true, build the mip pyramid otherwise.
 * @return Code for the requested stage, retained by the fullscreen program.
 */
inline std::string D3D12CapturePrefilter(bool convolution) {
    std::string source(capturePrefilterD3D12Prelude);
    source.append(
        convolution ? "#define NXR_RENDER_FILTER_ENVIRONMENT 1\n"
                    : "#define NXR_RENDER_FILTER_ENVIRONMENT 0\n");
    source.append(kD3D12CapturePrefilterKernel);
    source.append(capturePrefilterD3D12Main);
    return source;
}

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_D3D12_CAPTURE_PREFILTER_H
