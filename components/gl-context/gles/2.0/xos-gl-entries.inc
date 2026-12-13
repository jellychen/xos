/*
 * Entry points used by GLES 2.0. Expanded for storage and lookup.
 */
#include "../../common.inc"

XOS_GL_ENTRY(void, ActiveTexture, (GLenum))
XOS_GL_ENTRY(void, BindBuffer, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindFramebuffer, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindRenderbuffer, (GLenum, GLuint))
XOS_GL_ENTRY(void, BindTexture, (GLenum, GLuint))
XOS_GL_ENTRY(void, BlendColor, (GLfloat, GLfloat, GLfloat, GLfloat))
XOS_GL_ENTRY(void, BlendEquationSeparate, (GLenum, GLenum))
XOS_GL_ENTRY(void, BlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum))
XOS_GL_ENTRY(void, ClearDepthf, (GLfloat))
XOS_GL_ENTRY(void, DepthRangef, (GLfloat, GLfloat))
XOS_GL_ENTRY(void, DisableVertexAttribArray, (GLuint))
XOS_GL_ENTRY(void, EnableVertexAttribArray, (GLuint))
XOS_GL_ENTRY(void, GetVertexAttribiv, (GLuint, GLenum, GLint*))
XOS_GL_ENTRY(void, Hint, (GLenum, GLenum))
XOS_GL_ENTRY(void, PolygonOffset, (GLfloat, GLfloat))
XOS_GL_ENTRY(void, SampleCoverage, (GLfloat, GLboolean))
XOS_GL_ENTRY(void, StencilFuncSeparate, (GLenum, GLenum, GLint, GLuint))
XOS_GL_ENTRY(void, StencilMaskSeparate, (GLenum, GLuint))
XOS_GL_ENTRY(void, StencilOpSeparate, (GLenum, GLenum, GLenum, GLenum))
XOS_GL_ENTRY(void, UseProgram, (GLuint))
XOS_GL_ENTRY(void, GetVertexAttribPointerv, (GLuint, GLenum, void **))
XOS_GL_ENTRY(void, VertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *))
#if XOS_GL < 30 && XOS_GLES < 30
XOS_GL_ENTRY(void, GetVertexAttribfv, (GLuint, GLenum, GLfloat *))
XOS_GL_ENTRY(void, VertexAttrib4fv, (GLuint, const GLfloat *))
#endif
