/*
 * Entry points used by GLES 3.2. Expanded for storage and lookup.
 */
#include "../3.1/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BlendEquationSeparatei, (GLuint, GLenum, GLenum))
XOS_GL_ENTRY(void, BlendFuncSeparatei, (GLuint, GLenum, GLenum, GLenum, GLenum))
XOS_GL_ENTRY(void, ColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean))
XOS_GL_ENTRY(void, Disablei, (GLenum, GLuint))
XOS_GL_ENTRY(void, Enablei, (GLenum, GLuint))
XOS_GL_ENTRY(GLboolean, IsEnabledi, (GLenum, GLuint))
XOS_GL_ENTRY(void, MinSampleShading, (GLfloat))
XOS_GL_ENTRY(void, PatchParameteri, (GLenum, GLint))
XOS_GL_ENTRY(void, BlendEquationi, (GLuint, GLenum))
XOS_GL_ENTRY(void, PrimitiveBoundingBox, (GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat, GLfloat))
