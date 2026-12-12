/**
 * @file hlsl-emitter.cc
 * @brief Selects the Shader Model 5 HLSL lowering rules.
 */

#include "hlsl-emitter.h"
#include "../source.h"

namespace XOS::Glsl {

/**
 * @brief Emits Shader Model 5 HLSL from a checked translation unit.
 * @param program Typed AST borrowed for this call only.
 * @param source Caller-owned output replaced only on success.
 * @param diagnostic Optional owned error, cleared on success.
 * @return True when all declarations and operations can be represented.
 * @throws std::bad_alloc If output allocation fails.
 */
bool HlslEmitter::Generate(
    const GLSL::Program& program,
    std::string&         source,
    Diagnostic*          diagnostic) const {
    using namespace Detail::Source;
    return Translate(program, Target::HLSL, 50, source, diagnostic);
}

}
