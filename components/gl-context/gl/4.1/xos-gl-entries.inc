/*
 * Entry points used by GL 4.1. Expanded for storage and lookup.
 */
#include "../4.0/xos-gl-entries.inc"

XOS_GL_ENTRY(void, BindProgramPipeline, (GLuint))
XOS_GL_ENTRY(void, DepthRangeIndexed, (GLuint, GLdouble, GLdouble))
XOS_GL_ENTRY(void, GetDoublei_v, (GLenum, GLuint, GLdouble*))
XOS_GL_ENTRY(void, GetFloati_v, (GLenum, GLuint, GLfloat*))
XOS_GL_ENTRY(void, ScissorIndexedv, (GLuint, const GLint*))
XOS_GL_ENTRY(void, ViewportIndexedfv, (GLuint, const GLfloat*))
XOS_GL_ENTRY(void, GetVertexAttribLdv, (GLuint, GLenum, GLdouble *))
XOS_GL_ENTRY(void, VertexAttribL4dv, (GLuint, const GLdouble *))
