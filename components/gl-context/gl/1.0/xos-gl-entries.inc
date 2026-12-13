/*
 * Entry points used by GL 1.0. Expanded for storage and lookup.
 */
#include "../../common.inc"

XOS_GL_ENTRY(void, AlphaFunc, (GLenum, GLfloat))
XOS_GL_ENTRY(void, BlendFunc, (GLenum, GLenum))
XOS_GL_ENTRY(void, ClearDepth, (GLdouble))
XOS_GL_ENTRY(void, Color4f, (GLfloat, GLfloat, GLfloat, GLfloat))
XOS_GL_ENTRY(void, DepthRange, (GLdouble, GLdouble))
XOS_GL_ENTRY(void, GetDoublev, (GLenum, GLdouble*))
XOS_GL_ENTRY(void, LoadMatrixf, (const GLfloat*))
XOS_GL_ENTRY(void, LogicOp, (GLenum))
XOS_GL_ENTRY(void, MatrixMode, (GLenum))
XOS_GL_ENTRY(void, Normal3f, (GLfloat, GLfloat, GLfloat))
XOS_GL_ENTRY(void, PointSize, (GLfloat))
XOS_GL_ENTRY(void, PolygonMode, (GLenum, GLenum))
XOS_GL_ENTRY(void, ReadBuffer, (GLenum))
XOS_GL_ENTRY(void, ShadeModel, (GLenum))
XOS_GL_ENTRY(void, StencilFunc, (GLenum, GLint, GLuint))
XOS_GL_ENTRY(void, StencilMask, (GLuint))
XOS_GL_ENTRY(void, StencilOp, (GLenum, GLenum, GLenum))
XOS_GL_ENTRY(void, DrawBuffer, (GLenum))
XOS_GL_ENTRY(void, Hint, (GLenum, GLenum))
XOS_GL_ENTRY(void, Fogf, (GLenum, GLfloat))
XOS_GL_ENTRY(void, Fogfv, (GLenum, const GLfloat *))
XOS_GL_ENTRY(void, LightModelfv, (GLenum, const GLfloat *))
