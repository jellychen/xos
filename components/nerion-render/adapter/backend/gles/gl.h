/**
 * @file gl.h
 * @brief Select the GLES 3 ABI supplied by the platform chosen at build time.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_GL_H
#define NXR_RENDER_ADAPTER_GLES_GL_H

#if defined(NXR_RENDER_GLES_EAGL)
#include <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif

#endif
