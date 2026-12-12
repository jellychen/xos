/**
 * @file glsl-emitter.cc
 * @brief Selects the desktop GLSL or GLSL ES lowering rules.
 */

#include "glsl-emitter.h"
#include "../source.h"

namespace XOS::Glsl {

/**
 * @brief Resolves a default version for the selected dialect.
 * @param profile Requested language family.
 * @param version Explicit directive number or zero for the default.
 */
GlslEmitter::GlslEmitter(GlslProfile profile, unsigned version) noexcept
    : profile_(profile),
      version_(
          version                      ? version
          : profile == GlslProfile::ES ? 300
                                       : 450) {
}

/**
 * @brief Emits desktop GLSL or GLSL ES from a checked translation unit.
 * @param program Typed AST borrowed for this call only.
 * @param source Caller-owned output replaced only on success.
 * @param diagnostic Optional owned error, cleared on success.
 * @return True when all declarations and operations can be represented.
 * @throws std::bad_alloc If output allocation fails.
 */
bool GlslEmitter::Generate(
    const GLSL::Program& program,
    std::string&         source,
    Diagnostic*          diagnostic) const {
    using namespace Detail::Source;
    const auto target = profile_ == GlslProfile::ES ? Target::ESSL : Target::GLSL;
    return Translate(program, target, version_, source, diagnostic);
}

}
