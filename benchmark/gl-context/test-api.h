/**
 * @file test-api.h
 * @brief Native test fixture headers, independent of library dispatch.
 */

#ifndef BENCHMARK_GL_CONTEXT_TEST_API_H
#define BENCHMARK_GL_CONTEXT_TEST_API_H

#ifndef XOS_GL
#define XOS_GL 0
#endif
#ifndef XOS_GLES
#define XOS_GLES 0
#endif

#if XOS_GLES == 11
#include <GLES/gl.h>
#elif XOS_GLES == 20
#include <GLES2/gl2.h>
#elif XOS_GLES == 32
#include <GLES3/gl32.h>
#elif XOS_GLES == 31
#include <GLES3/gl31.h>
#elif XOS_GLES >= 30
#include <GLES3/gl3.h>
#else
#define GL_SILENCE_DEPRECATION
#if XOS_GL >= 31
#include <OpenGL/gl3.h>
#else
#include <OpenGL/gl.h>
#endif
#endif

#endif
