#pragma once
// OpenGL stubs for the SDL3 compatibility layer. The game's only direct GL
// usage is legacy stencil/scissor code in render_shapes; those paths are
// approximated or ignored while the renderer is ported.
using GLenum = unsigned int;
using GLfloat = float;
using GLint = int;
using GLuint = unsigned int;
using GLsizei = int;
using GLbitfield = unsigned int;
enum {
	GL_SCISSOR_TEST = 0x0C11, GL_STENCIL_TEST = 0x0B90, GL_STENCIL_BUFFER_BIT = 0x00000400,
	GL_ALWAYS = 0x0207, GL_EQUAL = 0x0202, GL_REPLACE = 0x1E01, GL_ZERO = 0,
	GL_KEEP = 0x1E00, GL_LINE_WIDTH = 0x0B21, GL_LINES = 0x0001
};
inline void glEnable(GLenum) {}
inline void glDisable(GLenum) {}
inline void glScissor(GLint, GLint, GLsizei, GLsizei) {}
inline void glClear(GLbitfield) {}
inline void glClearStencil(GLint) {}
inline void glStencilFunc(GLenum, GLint, GLuint) {}
inline void glStencilOp(GLenum, GLenum, GLenum) {}
inline void glGetFloatv(GLenum, GLfloat* out) { if(out) *out = 1.0f; }
inline void glLineWidth(GLfloat) {}
inline void glFlush() {}
