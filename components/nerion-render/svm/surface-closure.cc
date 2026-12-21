/**
 * @file surface-closure.cc
 * @brief Specialize dynamic closure weights for primary camera fragments.
 */

#include "surface-closure.h"
#include "compiler.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Replace known ray classes and path depths before uploading raster weights.
 * @details The original program remains shared with the tracer, which evaluates every
 * ray event independently. No material parameter enters a native pipeline key.
 * @throws std::bad_alloc On allocation failure during recompilation.
 */
void SurfaceClosure::PrepareForwardWeight() {
    /*
     * Constant authored weights and programs without ray predicates need no new rows.
     * Ray length is the only Light Path socket that still varies across camera hits.
     */
    forward_weight_  = weight_;
    forward_program_ = program_;

    /*
     * Folding an unbound object operand would turn the placeholder into a
     * permanent constant. The forward interpreter already knows the ray class.
     */
    if (!program_ || program_->ObjectFields()) {
        return;
    }
    const auto fixed = [](glm::vec4 row) {
        return (static_cast<unsigned>(row.x) & kSvmOpMask) == unsigned(SvmOp::LIGHT_PATH) &&
               static_cast<unsigned>(row.y) != LightPathState::kRayLength;
    };
    if (std::ranges::none_of(program_->Rows(), fixed)) {
        return;
    }

    /*
     * Each old physical lane now names a literal or a new virtual register. Resolve
     * all operands before writing the destination since the old allocation may alias
     * the final use of a source. Emit preserves clamping and folds literal arithmetic.
     */
    SvmCompiler                                 compiler;
    std::array<SvmValue, ShaderProgram::kLanes> lanes{};
    SvmValue                                    result{};
    try {
        for (const auto row : program_->Rows()) {
            const auto flags = static_cast<unsigned>(row.x);
            if (fixed(row)) {
                result = LightPathState{}.Read(static_cast<unsigned>(row.y), 0.f);
            } else {
                const auto read = [&](float value, unsigned mask) {
                    return flags & mask ? lanes[static_cast<unsigned>(value)] : SvmValue{value};
                };
                result = compiler.Emit(
                    static_cast<SvmOp>(flags & kSvmOpMask),
                    read(row.y, kSvmFirst),
                    read(row.z, kSvmSecond),
                    read(row.w, kSvmThird),
                    (flags & kSvmSaturate) != 0);
            }
            lanes[flags >> kSvmDestinationShift] = result;
        }
        if (const auto* index = std::get_if<unsigned>(&result)) {
            forward_program_ = compiler.Finish(*index);
        } else {
            forward_weight_ = std::get<float>(result);
            forward_program_.reset();
        }
    } catch (const std::domain_error&) {
        /*
         * Newly literal math can overflow even for a valid dynamic graph. Keep the
         * original executable in this case, including its device arithmetic semantics.
         */
        return;
    }
}

}  // namespace XOS::Nerion
