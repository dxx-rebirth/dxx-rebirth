/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

/* The part of OpenGL ES 1.1 that the game uses, on top of OpenGL ES 2 or
 * WebGL.  Drawing is collected, and happens when the state changes.
 */

#pragma once

#include <GLES2/gl2.h>

#define GL_MODULATE	0x2100
#define GL_TEXTURE_ENV_MODE	0x2200
#define GL_TEXTURE_ENV	0x2300
#define GL_MODELVIEW	0x1700
#define GL_PROJECTION	0x1701
#define GL_SMOOTH	0x1D01
#define GL_ALPHA_TEST	0x0BC0
#define GL_PERSPECTIVE_CORRECTION_HINT	0x0C50
#define GL_VERTEX_ARRAY	0x8074
#define GL_COLOR_ARRAY	0x8076
#define GL_TEXTURE_COORD_ARRAY	0x8078
#define GL_GENERATE_MIPMAP	0x8191

namespace dcx::gles_shim {

struct statistics
{
	/* `calls` is what the game asked for, `draws` is what was sent */
	unsigned calls, draws, vertices;
};

/* Returns the numbers since the last call */
statistics take_statistics();
/* Draws everything that was collected.  Needed before the buffers are
 * swapped.
 */
void flush();

void alpha_func(GLenum func, GLfloat ref);
void bind_texture(GLenum target, GLuint texture);
void blend_func(GLenum src, GLenum dst);
void clear(GLbitfield mask);
void clear_color(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void color(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void color_pointer(GLint size, GLenum type, GLsizei stride, const void *data);
void cull_face(GLenum face);
void delete_textures(GLsizei n, const GLuint *textures);
void depth_func(GLenum func);
void depth_mask(GLboolean mask);
void disable(GLenum cap);
void disable_client_state(GLenum array);
void draw_arrays(GLenum mode, GLint first, GLsizei count);
void enable(GLenum cap);
void enable_client_state(GLenum array);
void finish();
void frustum(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f);
void gen_textures(GLsizei n, GLuint *textures);
void line_width(GLfloat width);
void load_identity();
void matrix_mode(GLenum mode);
void ortho(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f);
void point_size(GLfloat size);
void pop_matrix();
void push_matrix();
void read_pixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data);
void scale(GLfloat x, GLfloat y, GLfloat z);
void tex_coord_pointer(GLint size, GLenum type, GLsizei stride, const void *data);
void tex_image_2d(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *data);
void tex_parameterf(GLenum target, GLenum name, GLfloat value);
void tex_parameteri(GLenum target, GLenum name, GLint value);
void translate(GLfloat x, GLfloat y, GLfloat z);
void vertex_pointer(GLint size, GLenum type, GLsizei stride, const void *data);
void viewport(GLint x, GLint y, GLsizei w, GLsizei h);
/* These are always on: smooth colors, correct perspective and the color of
 * a texture multiplied by the color of the vertices.
 */
static inline void ignore(GLenum, GLenum = 0, GLint = 0) {}

}

#ifndef DXX_GLES_SHIM_IMPLEMENTATION
#define glAlphaFunc	::dcx::gles_shim::alpha_func
#define glBindTexture	::dcx::gles_shim::bind_texture
#define glBlendFunc	::dcx::gles_shim::blend_func
#define glClear	::dcx::gles_shim::clear
#define glClearColor	::dcx::gles_shim::clear_color
#define glColor4f	::dcx::gles_shim::color
#define glColorPointer	::dcx::gles_shim::color_pointer
#define glCullFace	::dcx::gles_shim::cull_face
#define glDeleteTextures	::dcx::gles_shim::delete_textures
#define glDepthFunc	::dcx::gles_shim::depth_func
#define glDepthMask	::dcx::gles_shim::depth_mask
#define glDisable	::dcx::gles_shim::disable
#define glDisableClientState	::dcx::gles_shim::disable_client_state
#define glDrawArrays	::dcx::gles_shim::draw_arrays
#define glEnable	::dcx::gles_shim::enable
#define glEnableClientState	::dcx::gles_shim::enable_client_state
#define glFinish	::dcx::gles_shim::finish
#define glFrustumf	::dcx::gles_shim::frustum
#define glGenTextures	::dcx::gles_shim::gen_textures
#define glHint	::dcx::gles_shim::ignore
#define glLineWidth	::dcx::gles_shim::line_width
#define glLoadIdentity	::dcx::gles_shim::load_identity
#define glMatrixMode	::dcx::gles_shim::matrix_mode
#define glOrthof	::dcx::gles_shim::ortho
#define glPointSize	::dcx::gles_shim::point_size
#define glPopMatrix	::dcx::gles_shim::pop_matrix
#define glPushMatrix	::dcx::gles_shim::push_matrix
#define glReadPixels	::dcx::gles_shim::read_pixels
#define glScalef	::dcx::gles_shim::scale
#define glShadeModel	::dcx::gles_shim::ignore
#define glTexCoordPointer	::dcx::gles_shim::tex_coord_pointer
#define glTexEnvi	::dcx::gles_shim::ignore
#define glTexImage2D	::dcx::gles_shim::tex_image_2d
#define glTexParameterf	::dcx::gles_shim::tex_parameterf
#define glTexParameteri	::dcx::gles_shim::tex_parameteri
#define glTranslatef	::dcx::gles_shim::translate
#define glVertexPointer	::dcx::gles_shim::vertex_pointer
#define glViewport	::dcx::gles_shim::viewport
#endif
