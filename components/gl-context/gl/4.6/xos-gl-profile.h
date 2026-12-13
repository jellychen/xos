/**
 * @file xos-gl-profile.h
 * @brief OpenGL 4.6 core state and supported query targets.
 */

#ifndef XOS_GL_CONTEXT_GL46_PROFILE_H
#define XOS_GL_CONTEXT_GL46_PROFILE_H

#include "../../tokens.h"

#define XOS_GL 46
#define XOS_GLES 0
#define XOS_GL_HAS_QUERY 1
#define XOS_GL_HAS_INDEXED_QUERY 1

namespace XOS::GL::Detail {
/**
 * @brief Only targets legal for GL_CURRENT_QUERY on this profile.
 */
inline constexpr GLenum kQueryTargets[] = {
    GL_SAMPLES_PASSED,
    GL_PRIMITIVES_GENERATED,
    GL_TRANSFORM_FEEDBACK_PRIMITIVES_WRITTEN,
    GL_TIME_ELAPSED,
    GL_ANY_SAMPLES_PASSED,
    GL_ANY_SAMPLES_PASSED_CONSERVATIVE};
}

#endif
