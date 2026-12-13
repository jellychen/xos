/*
 * Entry points used by GL 3.0. Expanded for storage and lookup.
 */
#include "../2.1/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BindBufferBase, (GLenum, GLuint, GLuint))
XOS_GL_ENTRY(void, BindBufferRange, (GLenum, GLuint, GLuint, GLintptr, GLsizeiptr))
XOS_GL_ENTRY(void, BindFramebuffer, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindRenderbuffer, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindVertexArray, (GLuint))
XOS_GL_ENTRY(void, ColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean))
XOS_GL_ENTRY(void, Disablei, (GLenum, GLuint))
XOS_GL_ENTRY(void, Enablei, (GLenum, GLuint))
XOS_GL_ENTRY(void, GetIntegeri_v, (GLenum, GLuint, GLint*))
XOS_GL_ENTRY(GLboolean, IsEnabledi, (GLenum, GLuint))
XOS_GL_ENTRY(void, VertexAttribIPointer, (GLuint, GLint, GLenum, GLsizei, const void *))
XOS_GL_ENTRY(void, ClampColor, (GLenum, GLenum))
XOS_GL_ENTRY(void, GetVertexAttribfv, (GLuint, GLenum, GLfloat *))
XOS_GL_ENTRY(void, VertexAttrib4fv, (GLuint, const GLfloat *))
XOS_GL_ENTRY(void, GetVertexAttribIiv, (GLuint, GLenum, GLint *))
XOS_GL_ENTRY(void, VertexAttribI4iv, (GLuint, const GLint *))
XOS_GL_ENTRY(void, GetVertexAttribIuiv, (GLuint, GLenum, GLuint *))
XOS_GL_ENTRY(void, VertexAttribI4uiv, (GLuint, const GLuint *))
