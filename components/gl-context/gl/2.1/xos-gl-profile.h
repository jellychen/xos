/**
 * @file xos-gl-profile.h
 * @brief OpenGL 2.1 core state and supported query targets.
 */

#ifndef XOS_GL_CONTEXT_GL21_PROFILE_H
#define XOS_GL_CONTEXT_GL21_PROFILE_H

#include "../../tokens.h"

#define XOS_GL 21
#define XOS_GLES 0
#define XOS_GL_HAS_QUERY 1
#define XOS_GL_HAS_INDEXED_QUERY 0

namespace XOS::GL::Detail {
/**
 * @brief Only targets legal for GL_CURRENT_QUERY on this profile.
 */
inline constexpr GLenum kQueryTargets[] = {GL_SAMPLES_PASSED};
}

#endif
