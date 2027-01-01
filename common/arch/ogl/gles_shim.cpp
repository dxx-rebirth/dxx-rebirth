/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

#include "dxxsconf.h"
#if DXX_USE_GLES_SHIM
#define DXX_GLES_SHIM_IMPLEMENTATION
#include "gles_shim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "console.h"

namespace dcx::gles_shim {

namespace {

/* Indices have 16 bits.  Lines need four vertices for two of the game. */
constexpr std::size_t max_vertices{65536};
/* Used in turn, so that the driver does not wait for one in use */
constexpr std::size_t buffer_count{6};

using matrix = std::array<float, 16>;

constexpr matrix identity{{
	1, 0, 0, 0,
	0, 1, 0, 0,
	0, 0, 1, 0,
	0, 0, 0, 1,
}};

struct vertex
{
	/* after the projection */
	float x, y, z, w;
	float u, v;
	std::array<uint8_t, 4> rgba;
};
static_assert(sizeof(vertex) == 28);

/* Everything that must be equal for triangles to be drawn together */
struct draw_state
{
	GLuint texture;
	/* `src` is GL_ONE and `dst` is GL_ZERO if blending is disabled */
	GLenum src, dst;
	/* 0 if nothing has to be discarded */
	float alpha_ref;
	bool cull, depth_test, depth_mask;
	bool operator==(const draw_state &) const = default;
};

struct draw
{
	draw_state state;
	std::size_t first_index;
};

struct texture_info
{
	bool has_alpha{true};
	bool generate_mipmap{};
	/* OpenGL's defaults */
	GLint wrap_s{GL_REPEAT}, wrap_t{GL_REPEAT}, min_filter{GL_NEAREST_MIPMAP_LINEAR}, mag_filter{GL_LINEAR};
};

struct client_array
{
	const float *data;
	GLint size;
	bool enabled;
};

static struct
{
	bool blend, alpha_test, depth_test, cull, texturing;
	bool depth_mask{true};
	GLenum src{GL_ONE}, dst{GL_ZERO};
	float alpha_ref{};
	GLuint texture{};
	std::array<uint8_t, 4> rgba{{255, 255, 255, 255}};
	float line_width{1}, point_size{1};
	std::array<GLint, 4> viewport{};
	client_array position{}, color{}, tex_coord{};
	matrix modelview{identity}, projection{identity}, both{identity};
	bool projection_selected{}, matrix_changed{};
	std::vector<matrix> stack;
	GLbitfield pending_clear{};
} State;

/* What OpenGL was told */
static struct
{
	draw_state state{.texture = 0, .src = GL_ONE, .dst = GL_ZERO, .alpha_ref = 0, .cull = false, .depth_test = false, .depth_mask = true};
	GLuint program{};
	float alpha_ref_uniform{-1};
} Real;

static std::vector<vertex> Vertices;
static std::vector<uint16_t> Indices;
static std::vector<draw> Draws;
static std::vector<texture_info> Textures;
static std::array<GLuint, buffer_count> Vertex_buffers, Index_buffers;
static std::size_t Current_buffer;
static GLuint Program_opaque, Program_discard, White_texture;
static GLint Alpha_ref_uniform;
static statistics Statistics;

static matrix multiply(const matrix &a, const matrix &b)
{
	matrix r;
	for (unsigned c = 0; c < 4; ++c)
		for (unsigned i = 0; i < 4; ++i)
			r[c * 4 + i] = a[i] * b[c * 4] + a[4 + i] * b[c * 4 + 1] + a[8 + i] * b[c * 4 + 2] + a[12 + i] * b[c * 4 + 3];
	return r;
}

static void multiply_selected(const matrix &m)
{
	auto &selected = State.projection_selected ? State.projection : State.modelview;
	selected = multiply(selected, m);
	State.matrix_changed = true;
}

static GLuint compile(const GLenum type, std::initializer_list<const char *> source)
{
	const auto shader = glCreateShader(type);
	glShaderSource(shader, source.size(), source.begin(), nullptr);
	glCompileShader(shader);
	GLint ok{};
	glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		std::array<char, 1024> log{};
		glGetShaderInfoLog(shader, log.size(), nullptr, log.data());
		con_printf(CON_URGENT, "OpenGL: shader: %s", log.data());
	}
	return shader;
}

static GLuint link(const char *const define)
{
	const auto program = glCreateProgram();
	const auto vertex_shader = compile(GL_VERTEX_SHADER, {R"(
attribute vec4 position;
attribute vec2 texcoord;
attribute vec4 color;
varying vec2 v_texcoord;
varying vec4 v_color;
void main()
{
	v_texcoord = texcoord;
	v_color = color;
	gl_Position = position;
}
)"});
	const auto fragment_shader = compile(GL_FRAGMENT_SHADER, {define, R"(
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
uniform sampler2D tex;
varying vec2 v_texcoord;
varying vec4 v_color;
#ifdef DISCARD
uniform float alpha_ref;
#endif
void main()
{
	vec4 c = texture2D(tex, v_texcoord) * v_color;
#ifdef DISCARD
	if (c.a < alpha_ref)
		discard;
#endif
	gl_FragColor = c;
}
)"});
	glAttachShader(program, vertex_shader);
	glAttachShader(program, fragment_shader);
	glBindAttribLocation(program, 0, "position");
	glBindAttribLocation(program, 1, "texcoord");
	glBindAttribLocation(program, 2, "color");
	glLinkProgram(program);
	glDeleteShader(vertex_shader);
	glDeleteShader(fragment_shader);
	return program;
}

static void bind_real_texture(const GLuint texture)
{
	if (Real.state.texture != texture)
		glBindTexture(GL_TEXTURE_2D, Real.state.texture = texture);
}

static void set_capability(const GLenum cap, bool &real, const bool wanted)
{
	if (real == wanted)
		return;
	real = wanted;
	if (wanted)
		glEnable(cap);
	else
		glDisable(cap);
}

static void init()
{
	Program_opaque = link("");
	Program_discard = link("#define DISCARD\n");
	Alpha_ref_uniform = glGetUniformLocation(Program_discard, "alpha_ref");
	glGenBuffers(Vertex_buffers.size(), Vertex_buffers.data());
	glGenBuffers(Index_buffers.size(), Index_buffers.data());
	for (const GLuint i : {0, 1, 2})
		glEnableVertexAttribArray(i);
	glGenTextures(1, &White_texture);
	bind_real_texture(White_texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	static constexpr std::array<uint8_t, 4> white{{255, 255, 255, 255}};
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white.data());
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	/* Without blending, `src` and `dst` have no effect, so it never needs to
	 * be disabled. */
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ZERO);
	Vertices.reserve(max_vertices);
	Indices.reserve(max_vertices * 3);
}

static void apply(const draw_state &s)
{
	auto &real = Real.state;
	bind_real_texture(s.texture);
	if (real.src != s.src || real.dst != s.dst)
		glBlendFunc(real.src = s.src, real.dst = s.dst);
	set_capability(GL_CULL_FACE, real.cull, s.cull);
	set_capability(GL_DEPTH_TEST, real.depth_test, s.depth_test);
	if (real.depth_mask != s.depth_mask)
		glDepthMask(real.depth_mask = s.depth_mask);
	const auto program = s.alpha_ref > 0 ? Program_discard : Program_opaque;
	if (Real.program != program)
		glUseProgram(Real.program = program);
	if (s.alpha_ref > 0 && Real.alpha_ref_uniform != s.alpha_ref)
		glUniform1f(Alpha_ref_uniform, Real.alpha_ref_uniform = s.alpha_ref);
}

static void clear_now()
{
	if (const auto mask = std::exchange(State.pending_clear, 0))
	{
		if ((mask & GL_DEPTH_BUFFER_BIT) && !Real.state.depth_mask)
			glDepthMask(Real.state.depth_mask = true);
		glClear(mask);
	}
}

static void draw_collected()
{
	if (Indices.empty())
		return;
	clear_now();
	Current_buffer = (Current_buffer + 1) % buffer_count;
	glBindBuffer(GL_ARRAY_BUFFER, Vertex_buffers[Current_buffer]);
	glBufferData(GL_ARRAY_BUFFER, Vertices.size() * sizeof(vertex), Vertices.data(), GL_STREAM_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, Index_buffers[Current_buffer]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, Indices.size() * sizeof(Indices[0]), Indices.data(), GL_STREAM_DRAW);
	const auto offset = [](const std::size_t o) { return reinterpret_cast<const void *>(o); };
	glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(vertex), offset(offsetof(vertex, x)));
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vertex), offset(offsetof(vertex, u)));
	glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(vertex), offset(offsetof(vertex, rgba)));
	for (std::size_t i = 0; i < Draws.size(); ++i)
	{
		const auto &d = Draws[i];
		const auto end = i + 1 < Draws.size() ? Draws[i + 1].first_index : Indices.size();
		apply(d.state);
		glDrawElements(GL_TRIANGLES, end - d.first_index, GL_UNSIGNED_SHORT, offset(d.first_index * sizeof(Indices[0])));
	}
	Statistics.draws += Draws.size();
	Statistics.vertices += Vertices.size();
	Vertices.clear();
	Indices.clear();
	Draws.clear();
}

static texture_info &info(const GLuint texture)
{
	if (texture >= Textures.size())
		Textures.resize(texture + 256);
	return Textures[texture];
}

/* The bound texture is about to change */
static void draw_if_used(const GLuint texture)
{
	if (std::ranges::any_of(Draws, [texture](const draw &d) { return d.state.texture == texture; }))
		draw_collected();
}

static uint8_t to_byte(const float f)
{
	return static_cast<uint8_t>(std::clamp(f, 0.f, 1.f) * 255.f + .5f);
}

/* Adds the vertices for a line with a width of whole pixels, and its two
 * triangles.  A point is a very short line.
 */
static void add_sized(const vertex &a, const vertex &b, const float x, const float y)
{
	const auto first = static_cast<uint16_t>(Vertices.size());
	for (const auto &[p, sign] : {std::pair{&a, -1.f}, std::pair{&a, 1.f}, std::pair{&b, 1.f}, std::pair{&b, -1.f}})
	{
		auto &v = Vertices.emplace_back(*p);
		v.x += x * sign * p->w;
		v.y += y * sign * p->w;
	}
	for (const auto i : {0, 1, 2, 0, 2, 3})
		Indices.emplace_back(static_cast<uint16_t>(first + i));
}

static void add_line(const vertex &a, const vertex &b)
{
	/* half the line width in normalized device coordinates */
	const float x = State.line_width / State.viewport[2], y = State.line_width / State.viewport[3];
	/* OpenGL widens a line along the axis that it is steeper to */
	if (std::abs(b.x / b.w - a.x / a.w) * State.viewport[2] >= std::abs(b.y / b.w - a.y / a.w) * State.viewport[3])
		add_sized(a, b, 0, y);
	else
		add_sized(a, b, x, 0);
}

static void add_point(const vertex &p)
{
	const float x = State.point_size / State.viewport[2], y = State.point_size / State.viewport[3];
	auto a = p, b = p;
	a.x -= x * p.w;
	b.x += x * p.w;
	add_sized(a, b, 0, y);
}

static void enable(const GLenum cap, const bool on)
{
	switch (cap)
	{
		case GL_ALPHA_TEST:
			State.alpha_test = on;
			break;
		case GL_BLEND:
			State.blend = on;
			break;
		case GL_CULL_FACE:
			State.cull = on;
			break;
		case GL_DEPTH_TEST:
			State.depth_test = on;
			break;
		case GL_TEXTURE_2D:
			State.texturing = on;
			break;
	}
}

static client_array &get_client_array(const GLenum array)
{
	return array == GL_VERTEX_ARRAY ? State.position : array == GL_COLOR_ARRAY ? State.color : State.tex_coord;
}

}

statistics take_statistics()
{
	return std::exchange(Statistics, {});
}

void flush()
{
	draw_collected();
	clear_now();
}

void draw_arrays(const GLenum mode, const GLint first, const GLsizei count)
{
	if (!Program_opaque)
		init();
	++Statistics.calls;
	const std::size_t n = count;
	const auto is_sized = mode == GL_POINTS || mode == GL_LINES || mode == GL_LINE_LOOP || mode == GL_LINE_STRIP;
	if (n * 4 > max_vertices)
		return;
	if (Vertices.size() + n * (is_sized ? 4 : 1) > max_vertices)
		draw_collected();
	if (std::exchange(State.matrix_changed, false))
		State.both = multiply(State.projection, State.modelview);

	static std::vector<vertex> sized_vertices;
	if (is_sized)
		sized_vertices.clear();
	auto &out = is_sized ? sized_vertices : Vertices;
	const auto base = out.size();
	out.resize(base + n);
	const auto &m = State.both;
	const auto &position = State.position;
	const auto textured = State.texturing && State.texture;
	const auto use_color = State.color.enabled;
	const auto use_tex_coord = textured && State.tex_coord.enabled;
	auto p = position.data + first * position.size;
	auto c = State.color.data + (use_color ? first * 4 : 0);
	auto t = State.tex_coord.data + (use_tex_coord ? first * 2 : 0);
	uint8_t min_alpha{255};
	for (auto &v : std::span(out).subspan(base))
	{
		const float x = p[0], y = p[1], z = position.size > 2 ? p[2] : 0.f;
		p += position.size;
		v.x = m[0] * x + m[4] * y + m[8] * z + m[12];
		v.y = m[1] * x + m[5] * y + m[9] * z + m[13];
		v.z = m[2] * x + m[6] * y + m[10] * z + m[14];
		v.w = m[3] * x + m[7] * y + m[11] * z + m[15];
		if (use_tex_coord)
		{
			v.u = t[0];
			v.v = t[1];
			t += 2;
		}
		else
			v.u = v.v = 0;
		if (use_color)
		{
			v.rgba = {{to_byte(c[0]), to_byte(c[1]), to_byte(c[2]), to_byte(c[3])}};
			c += 4;
		}
		else
			v.rgba = State.rgba;
		min_alpha = std::min(min_alpha, v.rgba[3]);
	}

	const auto opaque = min_alpha == 255 && !(textured && Textures[State.texture].has_alpha);
	/* Opaque triangles look the same without this blending, and are cheaper
	 * to draw. */
	const auto blend = State.blend && !(opaque && State.src == GL_SRC_ALPHA && State.dst == GL_ONE_MINUS_SRC_ALPHA);
	const draw_state state{
		.texture = textured ? State.texture : White_texture,
		.src = blend ? State.src : GL_ONE,
		.dst = blend ? State.dst : GL_ZERO,
		.alpha_ref = State.alpha_test && !opaque ? State.alpha_ref : 0,
		.cull = State.cull && !is_sized,
		.depth_test = State.depth_test,
		.depth_mask = State.depth_mask,
	};
	if (Draws.empty() || Draws.back().state != state)
		Draws.emplace_back(draw{state, Indices.size()});

	const auto index = [base](const std::size_t i) {
		Indices.emplace_back(static_cast<uint16_t>(base + i));
	};
	switch (mode)
	{
		case GL_TRIANGLE_FAN:
			for (std::size_t i = 2; i < n; ++i)
			{
				index(0);
				index(i - 1);
				index(i);
			}
			break;
		case GL_TRIANGLE_STRIP:
			for (std::size_t i = 2; i < n; ++i)
			{
				index(i - 2 + (i & 1));
				index(i - 1 - (i & 1));
				index(i);
			}
			break;
		case GL_TRIANGLES:
			for (std::size_t i = 0; i < n; ++i)
				index(i);
			break;
		case GL_POINTS:
			for (const auto &v : out)
				add_point(v);
			break;
		case GL_LINES:
			for (std::size_t i = 1; i < n; i += 2)
				add_line(out[i - 1], out[i]);
			break;
		case GL_LINE_LOOP:
			if (n > 2)
				add_line(out[n - 1], out[0]);
			[[fallthrough]];
		case GL_LINE_STRIP:
			for (std::size_t i = 1; i < n; ++i)
				add_line(out[i - 1], out[i]);
			break;
	}
}

void alpha_func(GLenum, const GLfloat ref)
{
	/* The game only uses GL_GEQUAL */
	State.alpha_ref = ref;
}

void bind_texture(GLenum, const GLuint texture)
{
	State.texture = texture;
	info(texture);
}

void blend_func(const GLenum src, const GLenum dst)
{
	State.src = src;
	State.dst = dst;
}

void clear(const GLbitfield mask)
{
	draw_collected();
	/* Wait for the first drawing.  This merges clearing the picture after
	 * the buffers were swapped with clearing the depth later.  In a browser,
	 * it also keeps the picture until it was shown, as there is nothing to
	 * swap.
	 */
	State.pending_clear |= mask;
}

void clear_color(const GLfloat r, const GLfloat g, const GLfloat b, const GLfloat a)
{
	static std::array<float, 4> real{};
	const std::array<float, 4> wanted{{r, g, b, a}};
	if (real == wanted)
		return;
	real = wanted;
	flush();
	glClearColor(r, g, b, a);
}

void color(const GLfloat r, const GLfloat g, const GLfloat b, const GLfloat a)
{
	State.rgba = {{to_byte(r), to_byte(g), to_byte(b), to_byte(a)}};
}

void vertex_pointer(const GLint size, GLenum, GLsizei, const void *const data)
{
	State.position.data = static_cast<const float *>(data);
	State.position.size = size;
}

/* The game always uses four floats for a color and two for a texture
 * coordinate.
 */
void color_pointer(GLint, GLenum, GLsizei, const void *const data)
{
	State.color.data = static_cast<const float *>(data);
}

void tex_coord_pointer(GLint, GLenum, GLsizei, const void *const data)
{
	State.tex_coord.data = static_cast<const float *>(data);
}

void enable_client_state(const GLenum array)
{
	get_client_array(array).enabled = true;
}

void disable_client_state(const GLenum array)
{
	get_client_array(array).enabled = false;
}

void cull_face(const GLenum face)
{
	static GLenum real{GL_BACK};
	if (real == face)
		return;
	draw_collected();
	glCullFace(real = face);
}

void depth_func(const GLenum func)
{
	static GLenum real{GL_LESS};
	if (real == func)
		return;
	draw_collected();
	glDepthFunc(real = func);
}

void depth_mask(const GLboolean mask)
{
	State.depth_mask = mask;
}

void enable(const GLenum cap)
{
	enable(cap, true);
}

void disable(const GLenum cap)
{
	enable(cap, false);
}

void finish()
{
	flush();
	glFinish();
}

void line_width(const GLfloat width)
{
	State.line_width = width;
}

void point_size(const GLfloat size)
{
	State.point_size = size;
}

void viewport(const GLint x, const GLint y, const GLsizei w, const GLsizei h)
{
	const std::array<GLint, 4> wanted{{x, y, w, h}};
	if (State.viewport == wanted)
		return;
	draw_collected();
	State.viewport = wanted;
	glViewport(x, y, w, h);
}

void matrix_mode(const GLenum mode)
{
	State.projection_selected = mode == GL_PROJECTION;
}

void load_identity()
{
	(State.projection_selected ? State.projection : State.modelview) = identity;
	State.matrix_changed = true;
}

void push_matrix()
{
	State.stack.emplace_back(State.modelview);
}

void pop_matrix()
{
	if (State.stack.empty())
		return;
	State.modelview = State.stack.back();
	State.stack.pop_back();
	State.matrix_changed = true;
}

void translate(const GLfloat x, const GLfloat y, const GLfloat z)
{
	multiply_selected({{
		1, 0, 0, 0,
		0, 1, 0, 0,
		0, 0, 1, 0,
		x, y, z, 1,
	}});
}

void scale(const GLfloat x, const GLfloat y, const GLfloat z)
{
	multiply_selected({{
		x, 0, 0, 0,
		0, y, 0, 0,
		0, 0, z, 0,
		0, 0, 0, 1,
	}});
}

void ortho(const GLfloat l, const GLfloat r, const GLfloat b, const GLfloat t, const GLfloat n, const GLfloat f)
{
	multiply_selected({{
		2 / (r - l), 0, 0, 0,
		0, 2 / (t - b), 0, 0,
		0, 0, -2 / (f - n), 0,
		-(r + l) / (r - l), -(t + b) / (t - b), -(f + n) / (f - n), 1,
	}});
}

void frustum(const GLfloat l, const GLfloat r, const GLfloat b, const GLfloat t, const GLfloat n, const GLfloat f)
{
	multiply_selected({{
		2 * n / (r - l), 0, 0, 0,
		0, 2 * n / (t - b), 0, 0,
		(r + l) / (r - l), (t + b) / (t - b), -(f + n) / (f - n), -1,
		0, 0, -2 * f * n / (f - n), 0,
	}});
}

void gen_textures(const GLsizei n, GLuint *const textures)
{
	glGenTextures(n, textures);
	for (const auto t : std::span(textures, n))
		info(t) = {};
}

void delete_textures(const GLsizei n, const GLuint *const textures)
{
	for (const auto t : std::span(textures, n))
	{
		draw_if_used(t);
		if (State.texture == t)
			State.texture = 0;
		if (Real.state.texture == t)
			Real.state.texture = 0;
	}
	glDeleteTextures(n, textures);
}

void tex_image_2d(GLenum, const GLint level, GLint, const GLsizei w, const GLsizei h, GLint, const GLenum format, const GLenum type, const void *const data)
{
	if (!Program_opaque)
		init();
	draw_if_used(State.texture);
	bind_real_texture(State.texture);
	auto &t = info(State.texture);
	t.has_alpha = format != GL_RGB && format != GL_LUMINANCE;
	glTexImage2D(GL_TEXTURE_2D, level, format, w, h, 0, format, type, data);
	if (t.generate_mipmap)
		glGenerateMipmap(GL_TEXTURE_2D);
}

void tex_parameteri(GLenum, const GLenum name, const GLint value)
{
	auto &t = info(State.texture);
	if (name == GL_GENERATE_MIPMAP)
	{
		t.generate_mipmap = value;
		return;
	}
	auto &tracked =
		name == GL_TEXTURE_WRAP_S ? t.wrap_s :
		name == GL_TEXTURE_WRAP_T ? t.wrap_t :
		name == GL_TEXTURE_MIN_FILTER ? t.min_filter : t.mag_filter;
	if (tracked == value)
		return;
	tracked = value;
	draw_if_used(State.texture);
	bind_real_texture(State.texture);
	glTexParameteri(GL_TEXTURE_2D, name, value);
}

void tex_parameterf(GLenum, const GLenum name, const GLfloat value)
{
	draw_if_used(State.texture);
	bind_real_texture(State.texture);
	glTexParameterf(GL_TEXTURE_2D, name, value);
}

void read_pixels(const GLint x, const GLint y, const GLsizei w, const GLsizei h, const GLenum format, GLenum, void *const data)
{
	flush();
	if (format == GL_RGBA)
	{
		glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, data);
		return;
	}
	/* Only RGBA always works */
	const std::size_t pixels = w * h;
	std::vector<uint8_t> rgba(pixels * 4);
	glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
	const auto rgb = static_cast<uint8_t *>(data);
	for (std::size_t i = 0; i < pixels; ++i)
		std::copy_n(&rgba[i * 4], 3, &rgb[i * 3]);
}

}
#endif
