/*
 * Entry points used by GLES 3.1. Expanded for storage and lookup.
 */
#include "../3.0/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BindImageTexture, (GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum))
XOS_GL_ENTRY(void, BindProgramPipeline, (GLuint))
XOS_GL_ENTRY(void, SampleMaski, (GLuint, GLbitfield))
XOS_GL_ENTRY(void, BindVertexBuffer, (GLuint, GLuint, GLintptr, GLsizei))
XOS_GL_ENTRY(void, VertexAttribBinding, (GLuint, GLuint))
XOS_GL_ENTRY(void, VertexBindingDivisor, (GLuint, GLuint))
XOS_GL_ENTRY(void, VertexAttribFormat, (GLuint, GLint, GLenum, GLboolean, GLuint))
XOS_GL_ENTRY(void, VertexAttribIFormat, (GLuint, GLint, GLenum, GLuint))
XOS_GL_ENTRY(const unsigned char*, GetString, (GLenum))
