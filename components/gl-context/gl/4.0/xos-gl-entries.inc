/*
 * Entry points used by GL 4.0. Expanded for storage and lookup.
 */
#include "../3.3/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BindTransformFeedback, (GLenum, GLuint))
XOS_GL_ENTRY(void, BlendEquationSeparatei, (GLuint, GLenum, GLenum))
XOS_GL_ENTRY(void, BlendFuncSeparatei, (GLuint, GLenum, GLenum, GLenum, GLenum))
XOS_GL_ENTRY(void, GetQueryIndexediv, (GLenum, GLuint, GLenum, GLint*))
XOS_GL_ENTRY(void, MinSampleShading, (GLfloat))
XOS_GL_ENTRY(void, PatchParameteri, (GLenum, GLint))
XOS_GL_ENTRY(void, PatchParameterfv, (GLenum, const GLfloat *))
