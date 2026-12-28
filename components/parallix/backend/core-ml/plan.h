/**
 * @file plan.h
 * @brief Report planned Core ML placement without implying hardware telemetry.
 */

#ifndef PARALLIX_BACKEND_CORE_ML_PLAN_H
#define PARALLIX_BACKEND_CORE_ML_PLAN_H

#include "../../core/dispatch.h"

namespace XOS::Parallix::CoreMl {

/**
 * @brief Summary of the Core ML compute plan for one specialized model.
 */
struct Plan {
    /**
     * @brief Total layer count, including layers without placement information.
     */
    std::size_t layers_ = 0;

    /**
     * @brief Layers for which Core ML lists the Neural Engine as supported.
     */
    std::size_t supported_ = 0;

    /**
     * @brief Layers for which Core ML prefers the Neural Engine.
     */
    std::size_t preferred_ = 0;

    /**
     * @brief Check whether this plan qualifies for the strict Core ML backend.
     * @return True only when every layer prefers the Neural Engine.
     */
    [[nodiscard]] bool PrefersNeuralEngine() const noexcept {
        return layers_ && preferred_ == layers_ && supported_ == layers_;
    }
};

/**
 * @brief Inspect planned hardware usage without executing or modifying output.
 * @param kernel Dense program.
 * @param dispatch Borrowed model shapes, weights and bindings.
 * @return Placement summary for the Core ML CPU and Neural Engine configuration.
 * @throws std::invalid_argument For unsupported shapes or graphs.
 * @throws std::runtime_error For unavailable Core ML services or compilation failure.
 * @throws std::length_error For an oversized model.
 */
[[nodiscard]] Plan Inspect(const Kernel& kernel, const Dispatch& dispatch);

}  // namespace XOS::Parallix::CoreMl

#endif
