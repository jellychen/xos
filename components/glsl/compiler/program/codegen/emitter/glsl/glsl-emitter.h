/**
 * @file glsl-emitter.h
 * @brief Declares direct AST generation for desktop GLSL or GLSL ES.
 */

#ifndef XOS_GLSL_EMITTER_GLSL_GLSL_EMITTER_H
#define XOS_GLSL_EMITTER_GLSL_GLSL_EMITTER_H

#include "../../codegen.h"

namespace XOS::Glsl {

/**
 * @brief Selects the language family independently of the input profile.
 */
enum class GlslProfile {
    /**
     * @brief Desktop OpenGL shading language.
     */
    DESKTOP,

    /**
     * @brief OpenGL ES shading language.
     */
    ES
};

/**
 * @brief Generates desktop GLSL or GLSL ES with no shared mutable state.
 * Concurrent callers must keep the AST stable and use separate outputs.
 */
class GlslEmitter final : public GLSL::Codegen {
public:

    /**
     * @brief Selects the output dialect and version.
     * @param profile Desktop GLSL or ESSL.
     * @param version Numeric version directive, or zero for desktop 450 or ES 300.
     */
    explicit GlslEmitter(GlslProfile profile = GlslProfile::DESKTOP, unsigned version = 0) noexcept;

    /**
     * @brief Emits desktop GLSL or GLSL ES from a checked translation unit.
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

private:

    /**
     * @brief Requested language family.
     */
    GlslProfile profile_;

    /**
     * @brief Resolved directive number, checked when generating.
     */
    unsigned version_;
};

}

#endif
