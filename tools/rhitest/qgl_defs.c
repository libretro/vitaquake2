/* The qgl table itself, which libretro.c defines in the core */
#ifdef SCENE_REAL_GL
#include <GL/gl.h>
#else
#include "../../ref_gl/rhi/rhi_gl.h"
#endif

#ifndef APIENTRY
#define APIENTRY
#endif
#ifndef GLclampf
#define GLclampf GLfloat
#define GLclampd GLdouble
#endif
#if defined(__MINGW32__) && defined(__i386__)
#undef APIENTRY
#define APIENTRY
#endif

void (APIENTRY *qglBlendFunc)(GLenum, GLenum);
void (APIENTRY *qglTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *);
void (APIENTRY *qglTexParameteri)(GLenum, GLenum, GLint);
void (APIENTRY *qglBindFramebuffer)(GLenum, GLuint);
void (APIENTRY *qglGenerateMipmap)(GLenum);
void (APIENTRY *qglTexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const GLvoid *);
void (APIENTRY *qglDepthMask)(GLboolean);
void (APIENTRY *qglPushMatrix)(void);
void (APIENTRY *qglRotatef)(GLfloat, GLfloat, GLfloat, GLfloat);
void (APIENTRY *qglTranslatef)(GLfloat, GLfloat, GLfloat);
void (APIENTRY *qglDepthRange)(GLclampd, GLclampd);
void (APIENTRY *qglClear)(GLbitfield);
void (APIENTRY *qglEnable)(GLenum);
void (APIENTRY *qglDisable)(GLenum);
void (APIENTRY *qglPopMatrix)(void);
void (APIENTRY *qglGetFloatv)(GLenum, GLfloat *);
void (APIENTRY *qglOrtho)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
void (APIENTRY *qglFrustum)(GLdouble, GLdouble, GLdouble, GLdouble, GLdouble, GLdouble);
void (APIENTRY *qglLoadMatrixf)(const GLfloat *);
void (APIENTRY *qglLoadIdentity)(void);
void (APIENTRY *qglMatrixMode)(GLenum);
void (APIENTRY *qglBindTexture)(GLenum, GLuint);
void (APIENTRY *qglReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, GLvoid *);
void (APIENTRY *qglPolygonMode)(GLenum, GLenum);
void (APIENTRY *qglVertexPointer)(GLint, GLenum, GLsizei, const GLvoid *);
void (APIENTRY *qglColorPointer)(GLint, GLenum, GLsizei, const GLvoid *);
void (APIENTRY *qglTexCoordPointer)(GLint, GLenum, GLsizei, const GLvoid *);
void (APIENTRY *qglDrawElements)(GLenum, GLsizei, GLenum, const GLvoid *);
void (APIENTRY *qglClearColor)(GLclampf, GLclampf, GLclampf, GLclampf);
void (APIENTRY *qglCullFace)(GLenum);
void (APIENTRY *qglViewport)(GLint, GLint, GLsizei, GLsizei);
void (APIENTRY *qglDeleteTextures)(GLsizei, const GLuint *);
void (APIENTRY *qglClearStencil)(GLint);
void (APIENTRY *qglColor4f)(GLfloat, GLfloat, GLfloat, GLfloat);
void (APIENTRY *qglScissor)(GLint, GLint, GLsizei, GLsizei);
void (APIENTRY *qglEnableClientState)(GLenum);
void (APIENTRY *qglDisableClientState)(GLenum);
void (APIENTRY *qglStencilFunc)(GLenum, GLint, GLuint);
void (APIENTRY *qglStencilOp)(GLenum, GLenum, GLenum);
void (APIENTRY *qglScalef)(GLfloat, GLfloat, GLfloat);
void (APIENTRY *qglDepthFunc)(GLenum);
void (APIENTRY *qglTexEnvi)(GLenum, GLenum, GLint);
void (APIENTRY *qglAlphaFunc)(GLenum, GLclampf);
