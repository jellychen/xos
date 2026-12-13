/*
 * Entry points used by GL 4.3. Expanded for storage and lookup.
 */
#include "../4.2/xos-gl-entries.inc"
XOS_GL_ENTRY(void, BindVertexBuffer, (GLuint, GLuint, GLintptr, GLsizei))
XOS_GL_ENTRY(void, VertexAttribBinding, (GLuint, GLuint))
XOS_GL_ENTRY(void, VertexBindingDivisor, (GLuint, GLuint))
XOS_GL_ENTRY(void, VertexAttribFormat, (GLuint, GLint, GLenum, GLboolean, GLuint))
XOS_GL_ENTRY(void, VertexAttribIFormat, (GLuint, GLint, GLenum, GLuint))
XOS_GL_ENTRY(void, VertexAttribLFormat, (GLuint, GLint, GLenum, GLuint))
XOS_GL_ENTRY(void, VertexAttribLPointer, (GLuint, GLint, GLenum, GLsizei, const void *))
