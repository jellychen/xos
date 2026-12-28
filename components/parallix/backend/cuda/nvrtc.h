/**
 * @file nvrtc.h
 * @brief Compile CUDA C++ to PTX with NVRTC for a virtual architecture.
 */

#ifndef PARALLIX_BACKEND_CUDA_NVRTC_H
#define PARALLIX_BACKEND_CUDA_NVRTC_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::Cuda {

/**
 * @brief Compile CUDA C++ to PTX with NVRTC for a virtual architecture.
 * @param kernel Frozen scalar program.
 * @param architecture Compute capability as major times ten plus minor.
 * @return Owned PTX text ready for the CUDA driver.
 * @throws std::invalid_argument For an unsupported graph.
 * @throws std::runtime_error For compiler or target errors.
 */
[[nodiscard]] std::string CompilePtx(const Kernel& kernel, int architecture);

}  // namespace XOS::Parallix::Cuda

#endif
