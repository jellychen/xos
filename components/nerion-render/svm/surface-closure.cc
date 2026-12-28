/**
 * @file surface-closure.cc
 * @brief Specialize closure weights and material channels for primary camera fragments.
 */

#include "surface-closure.h"
#include "compiler.h"
#include "view-response.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion::Detail {

namespace {

/**
 * @brief Specialize one program for the primary camera without changing its source.
 * @param program Physical instruction rows shared with the path tracer.
 * @param uniform Optional destination for a fully constant closure weight.
 * @return A shorter program, the original on fallback, or null for a uniform weight.
 * @throws std::bad_alloc On allocation failure during recompilation.
 */
std::shared_ptr<const ShaderProgram> FoldCamera(
    const std::shared_ptr<const ShaderProgram>& program,
    float*                                      uniform = nullptr) {
    /*
     * Folding an unbound object operand would turn the placeholder into a
     * permanent constant. The forward interpreter already knows the ray class.
     */
    if (!program || program->ObjectFields()) {
        return program;
    }
    const auto fixed = [](glm::vec4 row) {
        return (static_cast<unsigned>(row.x) & kSvmOpMask) == unsigned(SvmOp::LIGHT_PATH) &&
               static_cast<unsigned>(row.y) != LightPathState::kRayLength;
    };
    if (std::ranges::none_of(program->Rows(), fixed)) {
        return program;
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
        for (const auto row : program->Rows()) {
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
        if (uniform && std::holds_alternative<float>(result)) {
            *uniform = std::get<float>(result);
            return {};
        }
        /*
         * Material channels retain a terminal even for a scalar constant.
         * This preserves their endpoint remapping and the device row layout.
         */
        auto camera = compiler.Finish(compiler.Terminal({result, result, result}));
        return camera->Rows().size() < program->Rows().size() ? camera : program;
    } catch (const std::domain_error&) {
        /*
         * Folding may expose literal overflow. Keep the original device
         * arithmetic in that case, without changing the path program.
         */
        return program;
    }
}

}

/**
 * @brief Fold camera-only predicates across weights and all four material channels.
 * @details Build only a changed channel list. All unmodified programs remain shared.
 * @throws std::bad_alloc On allocation failure during specialization.
 */
void SurfaceClosure::PrepareForward() {
    forward_weight_      = weight_;
    forward_program_     = FoldCamera(program_, &forward_weight_);
    const auto& response = material_.Standard()->view_response_;
    /*
     * Per-object binding patches whole responses after publication. Keep
     * their original ownership so no placement reads stale parameters.
     */
    if (!response || (response->normal_program_ && response->normal_program_->ObjectFields()) ||
        std::ranges::any_of(response->programs_, [](const auto& program) {
            return program && program->ObjectFields();
        })) {
        return;
    }
    std::shared_ptr<ViewResponse> camera;
    for (unsigned slot = 0; slot < ViewResponse::COUNT; ++slot) {
        const auto& source = response->programs_[slot];
        auto        folded = FoldCamera(source);
        if (folded == source) {
            continue;
        }
        if (!camera) {
            camera = std::make_shared<ViewResponse>(*response);
        }
        camera->programs_[slot] = std::move(folded);
    }
    forward_response_ = std::move(camera);
}

}
