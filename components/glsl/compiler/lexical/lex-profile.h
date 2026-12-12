/**
 * @file lex-profile.h
 * @brief Selects the desktop GLSL or embedded GLSL ES keyword and literal rules.
 */

#ifndef GLSL_LEX_PROFILE_H
#define GLSL_LEX_PROFILE_H

#include <cstdint>

namespace GLSL {

/**
 * @brief Language family; shader-stage and type-name resolution belong to the parser.
 */
enum class LexProfile : std::uint8_t {
    /**
     * @brief Desktop OpenGL Shading Language.
     */
    GLSL,

    /**
     * @brief OpenGL ES Shading Language, also called ESSL.
     */
    ESSL
};
}
#endif
