/**
 * @file shared-signals.h
 * @brief Address material values evaluated together at a single shading point.
 */

#ifndef NXR_RENDER_SVM_SHARED_SIGNALS_H
#define NXR_RENDER_SVM_SHARED_SIGNALS_H

#include "signal-outputs.h"
#include "opcode.h"

#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief A single straight-line program per shading point, independent of light selection.
 * @details Original channel and transport programs are immutable. All roots keep
 * live register values until the last leaf, including paths with zero blend weight.
 */
struct SharedSignals {
    /**
     * @brief Read all four explicit-coordinate channels into consecutive lanes.
     * @details The first argument is a view index and needs the same relocation as a scalar read.
     */
    static constexpr unsigned kImageRgba = static_cast<unsigned>(SvmOp::IMAGE_RGBA);

    /**
     * @brief Template rows with local texture indices and unbound object operands.
     */
    std::vector<glm::vec4> code_;

    /**
     * @brief One output mapping per leaf in the original accumulation order.
     */
    std::vector<SignalOutputs> outputs_;

    /**
     * @brief Component offset in the template and scalar source index per live binding.
     */
    std::vector<std::pair<unsigned, unsigned>> object_inputs_;
};

}  // namespace XOS::Nerion::Detail

#endif
