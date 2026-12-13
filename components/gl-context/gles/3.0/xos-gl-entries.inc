/*
 * Entry points used by GLES 3.0. Expanded for storage and lookup.
 */
#include "../2.0/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BindBufferBase, (GLenum, GLuint, GLuint))
XOS_GL_ENTRY(void, BindBufferRange, (GLenum, GLuint, GLuint, GLintptr, GLsizeiptr))
XOS_GL_ENTRY(void, BindSampler, (GLuint, GLuint))
XOS_GL_ENTRY(void, BindTransformFeedback, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindVertexArray, (GLuint))
XOS_GL_ENTRY(void, DrawBuffers, (GLsizei, const GLenum*))
XOS_GL_ENTRY(void, GetInteger64i_v, (GLenum, GLuint, GLint64*))
XOS_GL_ENTRY(void, GetIntegeri_v, (GLenum, GLuint, GLint*))
XOS_GL_ENTRY(void, GetQueryiv, (GLenum, GLenum, GLint*))
XOS_GL_ENTRY(void, ReadBuffer, (GLenum))
XOS_GL_ENTRY(void, VertexAttribIPointer, (GLuint, GLint, GLenum, GLsizei, const void *))
XOS_GL_ENTRY(void, VertexAttribDivisor, (GLuint, GLuint))
XOS_GL_ENTRY(void, GetVertexAttribfv, (GLuint, GLenum, GLfloat *))
XOS_GL_ENTRY(void, VertexAttrib4fv, (GLuint, const GLfloat *))
XOS_GL_ENTRY(void, GetVertexAttribIiv, (GLuint, GLenum, GLint *))
XOS_GL_ENTRY(void, VertexAttribI4iv, (GLuint, const GLint *))
XOS_GL_ENTRY(void, GetVertexAttribIuiv, (GLuint, GLenum, GLuint *))
XOS_GL_ENTRY(void, VertexAttribI4uiv, (GLuint, const GLuint *))
