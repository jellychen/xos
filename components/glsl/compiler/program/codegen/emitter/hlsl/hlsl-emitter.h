/**
 * @file hlsl-emitter.h
 * @brief Declares direct AST generation for Shader Model 5 HLSL.
 */

#ifndef XOS_GLSL_EMITTER_HLSL_HLSL_EMITTER_H
#define XOS_GLSL_EMITTER_HLSL_HLSL_EMITTER_H

#include "../../codegen.h"

namespace XOS::Glsl {

/**
 * @brief Generates Shader Model 5 HLSL with no shared mutable state.
 * Concurrent callers must keep the AST stable and use separate outputs.
 */
class HlslEmitter final : public GLSL::Codegen {
public:

    /**
     * @brief Emits Shader Model 5 HLSL from a checked translation unit.
     * @param program Typed AST borrowed for this call only.
     * @param source Caller-owned output replaced only on success.
     * @param diagnostic Optional owned error, cleared on success.
     * @return True when all declarations and operations can be represented.
     * @throws std::bad_alloc If output allocation fails.
     */
    [[nodiscard]] bool Generate(
        const GLSL::Program& program,
        std::string&         source,
        Diagnostic*          diagnostic = nullptr) const override;
};

}

#endif
