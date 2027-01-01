/*
 * Portions of this file are copyright Rebirth contributors and licensed as
 * described in COPYING.txt.
 * Portions of this file are copyright Parallax Software and licensed
 * according to the Parallax license below.
 * See COPYING.txt for license details.

THE COMPUTER CODE CONTAINED HEREIN IS THE SOLE PROPERTY OF PARALLAX
SOFTWARE CORPORATION ("PARALLAX").  PARALLAX, IN DISTRIBUTING THE CODE TO
END-USERS, AND SUBJECT TO ALL OF THE TERMS AND CONDITIONS HEREIN, GRANTS A
ROYALTY-FREE, PERPETUAL LICENSE TO SUCH END-USERS FOR USE BY SUCH END-USERS
IN USING, DISPLAYING,  AND CREATING DERIVATIVE WORKS THEREOF, SO LONG AS
SUCH USE, DISPLAY OR CREATION IS FOR NON-COMMERCIAL, ROYALTY OR REVENUE
FREE PURPOSES.  IN NO EVENT SHALL THE END-USER USE THE COMPUTER CODE
CONTAINED HEREIN FOR REVENUE-BEARING PURPOSES.  THE END-USER UNDERSTANDS
AND AGREES TO THE TERMS HEREIN AND ACCEPTS THE SAME BY USE OF THIS FILE.
COPYRIGHT 1993-1999 PARALLAX SOFTWARE CORPORATION.  ALL RIGHTS RESERVED.
*/

/*
 *
 * Routines to display title screens...
 *
 */


#include "dxxsconf.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <utility>

#if DXX_USE_OGL
#include "ogl_init.h"
#endif
#include "pstypes.h"
#include "timer.h"
#include "key.h"
#include "gr.h"
#include "palette.h"
#include "iff.h"
#include "pcx.h"
#include "physfsx.h"
#include "u_mem.h"
#include "joy.h"
#include "titles.h"
#include "gamefont.h"
#include "gameseq.h"
#include "dxxerror.h"
#include "robot.h"
#include "textures.h"
#include "screens.h"
#include "multi.h"
#include "digi.h"
#include "text.h"
#include "piggy.h"
#include "songs.h"
#include "config.h"
#include "movie.h"
#include "physfsrwops.h"
#if DXX_USE_SDLMIXER
#include <SDL_mixer.h>
#endif
#include "mission.h"
#include "mouse.h"
#include "console.h"
#include "args.h"
#include "strutil.h"

#include "partial_range.h"
#include <memory>

#if DXX_BUILD_DESCENT == 1
constexpr std::true_type EMULATING_D1{};
#endif

#if DXX_BUILD_DESCENT == 2
#define	SHAREWARE_ENDING_FILENAME	"ending.tex"
#endif
#define DEFAULT_BRIEFING_BKG		"brief03.pcx"

namespace dcx {

namespace {

constexpr uint8_t DOOR_DIV_INIT = 6;
static std::array<color_t, 7> Briefing_text_colors;
static color_t *Current_color;
static color_t Erase_color;

// added by Jan Bobrowski for variable-size menu screen
static int rescale_x(const grs_bitmap &cv_bitmap, int x)
{
	return x * cv_bitmap.bm_w / 320;
}

static int rescale_y(const grs_bitmap &cv_bitmap, int y)
{
	return y * cv_bitmap.bm_h / 200;
}

static int get_message_num(const char *&message)
{
	char *p;
	auto num = strtoul(message, &p, 10);
	while (*p && *p++ != '\n')		//	Get and drop eoln
		;
	message = p;
	return num;
}

enum class title_load_location : bool
{
	anywhere,
	from_hog_only,
};

struct title_screen : window
{
	grs_main_bitmap title_bm;
	fix64 timer;
#if DXX_BUILD_DESCENT == 1
	fix64 presentation_start;
#endif
	title_screen(grs_canvas &canvas) :
		window(canvas, 0, 0, canvas.cv_bitmap.bm_w, canvas.cv_bitmap.bm_h)
	{
	}
	virtual window_event_result event_handler(const d_event &) override;
};

#if DXX_BUILD_DESCENT == 1
/* The original game faded each title card for about 0.4 seconds, held it for
 * three seconds, faded it out, then left a short black transition.  Keeping
 * these as event-driven phases preserves input handling during the sequence.
 */
constexpr fix64 d1_title_fade_duration{F1_0 * 2 / 5};
constexpr fix64 d1_title_hold_duration{F1_0 * 3};
constexpr fix64 d1_title_black_duration{F1_0 * 2 / 5};
constexpr fix64 d1_title_fade_out_start{d1_title_fade_duration + d1_title_hold_duration};
constexpr fix64 d1_title_black_start{d1_title_fade_out_start + d1_title_fade_duration};
constexpr fix64 d1_title_total_duration{d1_title_black_start + d1_title_black_duration};

static void draw_d1_title_screen(title_screen &ts)
{
	show_fullscr(ts.w_canv, ts.title_bm);

	const auto elapsed{timer_query() - ts.presentation_start};
	uint8_t visible_fade_level;
	if (elapsed < d1_title_fade_duration)
		visible_fade_level = static_cast<uint8_t>(elapsed * (GR_FADE_LEVELS - 1) / d1_title_fade_duration);
	else if (elapsed < d1_title_fade_out_start)
		return;
	else if (elapsed < d1_title_black_start)
		visible_fade_level = static_cast<uint8_t>((d1_title_black_start - elapsed) * (GR_FADE_LEVELS - 1) / d1_title_fade_duration);
	else
		visible_fade_level = 0;

	gr_settransblend(ts.w_canv, gr_fade_level{visible_fade_level}, gr_blend::normal);
	gr_rect(ts.w_canv, 0, 0, ts.w_canv.cv_bitmap.bm_w - 1, ts.w_canv.cv_bitmap.bm_h - 1, BM_XRGB(0, 0, 0));
	gr_settransblend(ts.w_canv, GR_FADE_OFF, gr_blend::normal);
}
#endif

window_event_result title_screen::event_handler(const d_event &event)
{
	window_event_result result;

	switch (event.type)
	{
		case event_type::mouse_button_down:
			if (event_mouse_get_button(event) != mbtn::left)
				return window_event_result::ignored;
			else
			{
				return window_event_result::close;
			}
			break;

		case event_type::key_command:
			if ((result = call_default_handler(event)) == window_event_result::ignored)
				{
					return window_event_result::close;
				}
			return result;

#if DXX_MAX_BUTTONS_PER_JOYSTICK
		case event_type::joystick_button_down:
				return window_event_result::close;
#endif

		case event_type::idle:
			timer_delay2(50);

			if (timer_query() > timer)
			{
				return window_event_result::close;
			}
			break;

		case event_type::window_draw:
#if DXX_BUILD_DESCENT == 1
			draw_d1_title_screen(*this);
#else
			show_fullscr(w_canv, title_bm);
#endif
			break;

		case event_type::window_close:
			break;

		default:
			break;
	}
	return window_event_result::ignored;
}

static void show_title_screen(const char *filename)
{
	char new_filename[PATH_MAX] = "";

	auto ts = window_create<title_screen>(grd_curscreen->sc_canvas);

	strcat(new_filename,filename);
	filename = new_filename;

#if DXX_BUILD_DESCENT == 2
	ts->timer = timer_query() + i2f(3);
#endif
	switch (const auto read_result{pcx_read_bitmap_or_default(filename, ts->title_bm, gr_palette)}; read_result.index())
	{
		default:	// `default` is unreachable; all indexes are handled explicitly
			static_assert(std::variant_size_v<decltype(read_result)> == 3);
			break;
		case 0:
			[[likely]];
			break;
		case 1:
			con_printf(CON_URGENT, "%s:%u: failed to load title background \"%s\": PhysFS error: %s", __FILE__, __LINE__, filename, PHYSFS_getErrorByCode(*std::get_if<1>(&read_result)));
			break;
		case 2:
			con_printf(CON_URGENT, "%s:%u: failed to load title background \"%s\": PCX error: %s", __FILE__, __LINE__, filename, pcx_errormsg(*std::get_if<2>(&read_result)));
			break;
	}

	gr_palette_load( gr_palette );
#if DXX_BUILD_DESCENT == 1
	ts->presentation_start = timer_query();
	ts->timer = ts->presentation_start + d1_title_total_duration;
#endif
	event_process_all();
}

static void show_title_screen(const char *const filename, title_load_location /* from_hog_only */)
{
	show_title_screen(filename);
}

static void show_first_found_title_screen(const char *oem, const char *share, const char *macshare)
{
	const char *filename = oem;
	if ((PHYSFS_exists(filename)) ||
		(filename = share, PHYSFS_exists(filename)) ||
		(filename = macshare, PHYSFS_exists(filename))
		)
		show_title_screen(filename, title_load_location::from_hog_only);
}

#if DXX_USE_STEREOSCOPIC_RENDER
[[nodiscard]]
std::tuple<int /* x */, int /* y */, unsigned /* w */, unsigned /* h */> build_stereo_viewport_adjust(const StereoFormat stereo, const int x, const int y, const int w, const int h)
{
	auto v{gr_build_stereo_viewport_window(stereo, x, y, w, h)};
	auto &ry{std::get<1>(v)};
	ry = gr_build_stereo_viewport_offset_left_eye(stereo, ry);
	return v;
}

void stereo_viewport_copy(grs_canvas &canvas, int x, int y, int w, int h)
{
	const auto &&[dx, dy]{gr_build_stereo_viewport_offset_right_eye(VR_stereo, x, y, 1)};
#if DXX_USE_OGL
	ogl_ubitblt_cs(canvas, w, h, dx, dy, x, y);
#endif
}
#endif

}

}

namespace dsx {
#if DXX_BUILD_DESCENT == 2
int intro_played;
namespace {
static int DefineBriefingBox(const grs_bitmap &, const char *&buf);
}
#endif

void show_titles(void)
{
#if DXX_BUILD_DESCENT == 1
	const auto ensure_title_song = [] {
		if (songs_is_playing() != song_number::title)
			songs_play_song(song_number::title, 1);
	};
	const auto play_optional_movie = [](const char *const filename) {
		/* PlayMovie stops music before trying to open its input.  Avoid calling
		 * it for an absent optional movie, so a static title sequence can keep
		 * one continuous title-song playback.
		 */
		return PHYSFS_exists(filename)
			? PlayMovie({}, filename, play_movie_warn_missing::verbose)
			: movie_play_status::skipped;
	};

	if (CGameArg.SysNoTitles)
	{
		ensure_title_song();
		return;
	}

	// Try to play PSX intro movies if present (from extra1-h.mvl)
	if (play_optional_movie("starta.mve") == movie_play_status::skipped)
	{
		// No movie, fall back to static title screens
		ensure_title_song();
		show_first_found_title_screen(
			"macplay.pcx",	// Mac Shareware
			"mplaycd.pcx",	// Mac Registered
			"iplogo1.pcx"	// PC. Only down here because it's lowres ;-)
		);
	}

	if (play_optional_movie("startb.mve") == movie_play_status::skipped)
	{
		ensure_title_song();
		const bool resolution_at_least_640_480 = (SWIDTH >= 640 && SHEIGHT >= 480);
		auto &logo_hires_pcx = "logoh.pcx";
		auto &descent_hires_pcx = "descenth.pcx";
		show_title_screen((resolution_at_least_640_480 && PHYSFS_exists(logo_hires_pcx)) ? logo_hires_pcx : "logo.pcx", title_load_location::from_hog_only);
		show_title_screen((resolution_at_least_640_480 && PHYSFS_exists(descent_hires_pcx)) ? descent_hires_pcx : "descent.pcx", title_load_location::from_hog_only);
	}
	ensure_title_song();
#elif DXX_BUILD_DESCENT == 2
	int song_playing{0};

#define MOVIE_REQUIRED 1	//(!is_D2_OEM && !is_SHAREWARE && !is_MAC_SHARE)	// causes segfault

	const auto hiresmode{HIRESMODE};
	{       //show bundler screens
		const auto played = PlayMovie({}, "pre_i.mve", play_movie_warn_missing::verbose);
		if (played == movie_play_status::skipped)
		{
			char filename[12];
			strcpy(filename, hiresmode ? "pre_i1b.pcx" : "pre_i1.pcx");

			while (PHYSFS_exists(filename))
			{
				show_title_screen(filename, title_load_location::anywhere);
				filename[5]++;
			}
		}
	}

	auto played = PlayMovie("intro.tex", "intro.mve", play_movie_warn_missing::urgent);

	if (played != movie_play_status::skipped)
		intro_played = 1;
	else
	{                                               //didn't get intro movie, try titles

		played = PlayMovie({}, "titles.mve", play_movie_warn_missing::urgent);

		if (played == movie_play_status::skipped)
		{
			con_puts(CON_DEBUG, "Playing title song...");
			songs_play_song(song_number::title, 1);
			song_playing = 1;
			con_puts(CON_DEBUG, "Showing logo screens...");

			show_first_found_title_screen(
				hiresmode ? "iplogo1b.pcx" : "iplogo1.pcx", // OEM
				"iplogo1.pcx", // SHAREWARE
				"mplogo.pcx" // MAC SHAREWARE
				);
			show_first_found_title_screen(
				hiresmode ? "logob.pcx" : "logo.pcx", // OEM
				"logo.pcx", // SHAREWARE
				"plogo.pcx" // MAC SHAREWARE
				);
		}
	}

	{       //show bundler movie or screens
		auto played = movie_play_status::skipped;        //default is not played

		//check if OEM movie exists, so we don't stop the music if it doesn't
		if (RAIIPHYSFS_File{PHYSFS_openRead("oem.mve")})
		{
			played = PlayMovie({}, "oem.mve", play_movie_warn_missing::verbose);
			song_playing = 0;               //movie will kill sound
		}

		if (played == movie_play_status::skipped)
		{
			char filename[12];
			strcpy(filename, hiresmode ? "oem1b.pcx" : "oem1.pcx");
			while (PHYSFS_exists(filename))
			{
				show_title_screen(filename, title_load_location::anywhere);
				filename[3]++;
			}
		}
	}

	if (!song_playing)
	{
		con_puts(CON_DEBUG, "Playing title song...");
		songs_play_song(song_number::title, 1);
	}
	con_puts(CON_DEBUG, "Showing logo screen...");
	const auto filename = hiresmode ? "descentb.pcx" : "descent.pcx";
	if (PHYSFS_exists(filename))
		show_title_screen(filename, title_load_location::from_hog_only);
#endif
}

}

namespace dcx {
namespace {

//-----------------------------------------------------------------------------

struct msgstream
{
	int x;
	int y;
	color_t color;
	std::array<char, 2> ch;
};

struct briefing_screen {
	char    bs_name[13];                //  filename, eg merc01.  Assumes .lbm suffix.
	sbyte   level_num;
	sbyte   message_num;
	int     text_ulx, text_uly;         //  upper left x,y of text window
	int     text_width, text_height;    //  width and height of text window
};

#define	ENDING_LEVEL_NUM_OEMSHARE 0x7f
#define	ENDING_LEVEL_NUM_REGISTER 0x7e

constexpr briefing_screen D1_Briefing_screens_share[] = {
	{ "brief01.pcx",   0,  1,  13, 140, 290,  59 },
	{ "brief02.pcx",   0,  2,  27,  34, 257, 177 },
	{ "brief03.pcx",   0,  3,  20,  22, 257, 177 },
	{ "brief02.pcx",   0,  4,  27,  34, 257, 177 },
	{ "moon01.pcx",    1,  5,  10,  10, 300, 170 }, // level 1
	{ "moon01.pcx",    2,  6,  10,  10, 300, 170 }, // level 2
	{ "moon01.pcx",    3,  7,  10,  10, 300, 170 }, // level 3
	{ "venus01.pcx",   4,  8,  15, 15, 300,  200 }, // level 4
	{ "venus01.pcx",   5,  9,  15, 15, 300,  200 }, // level 5
	{ "brief03.pcx",   6, 10,  20,  22, 257, 177 },
	{ "merc01.pcx",    6, 10,  10, 15, 300, 200 }, // level 6
	{ "merc01.pcx",    7, 11,  10, 15, 300, 200 }, // level 7
	{ "end01.pcx",   ENDING_LEVEL_NUM_OEMSHARE,  1,  23, 40, 320, 200 }, // shareware end
};

constexpr briefing_screen D1_Briefing_screens_full[] = {
	{ "brief01.pcx",   0,  1,  13, 140, 290,  59 },
	{ "brief02.pcx",   0,  2,  27,  34, 257, 177 },
	{ "brief03.pcx",   0,  3,  20,  22, 257, 177 },
	{ "brief02.pcx",   0,  4,  27,  34, 257, 177 },
	{ "moon01.pcx",    1,  5,  10,  10, 300, 170 }, // level 1
	{ "moon01.pcx",    2,  6,  10,  10, 300, 170 }, // level 2
	{ "moon01.pcx",    3,  7,  10,  10, 300, 170 }, // level 3
	{ "venus01.pcx",   4,  8,  15, 15, 300,  200 }, // level 4
	{ "venus01.pcx",   5,  9,  15, 15, 300,  200 }, // level 5
	{ "brief03.pcx",   6, 10,  20,  22, 257, 177 },
	{ "merc01.pcx",    6, 11,  10, 15, 300, 200 },  // level 6
	{ "merc01.pcx",    7, 12,  10, 15, 300, 200 },  // level 7
	{ "brief03.pcx",   8, 13,  20,  22, 257, 177 },
	{ "mars01.pcx",    8, 14,  10, 100, 300,  200 }, // level 8
	{ "mars01.pcx",    9, 15,  10, 100, 300,  200 }, // level 9
	{ "brief03.pcx",  10, 16,  20,  22, 257, 177 },
	{ "mars01.pcx",   10, 17,  10, 100, 300,  200 }, // level 10
	{ "jup01.pcx",    11, 18,  10, 40, 300,  200 }, // level 11
	{ "jup01.pcx",    12, 19,  10, 40, 300,  200 }, // level 12
	{ "brief03.pcx",  13, 20,  20,  22, 257, 177 },
	{ "jup01.pcx",    13, 21,  10, 40, 300,  200 }, // level 13
	{ "jup01.pcx",    14, 22,  10, 40, 300,  200 }, // level 14
	{ "saturn01.pcx", 15, 23,  10, 40, 300,  200 }, // level 15
	{ "brief03.pcx",  16, 24,  20,  22, 257, 177 },
	{ "saturn01.pcx", 16, 25,  10, 40, 300,  200 }, // level 16
	{ "brief03.pcx",  17, 26,  20,  22, 257, 177 },
	{ "saturn01.pcx", 17, 27,  10, 40, 300,  200 }, // level 17
	{ "uranus01.pcx", 18, 28,  100, 100, 300,  200 }, // level 18
	{ "uranus01.pcx", 19, 29,  100, 100, 300,  200 }, // level 19
	{ "uranus01.pcx", 20, 30,  100, 100, 300,  200 }, // level 20
	{ "uranus01.pcx", 21, 31,  100, 100, 300,  200 }, // level 21
	{ "neptun01.pcx", 22, 32,  10, 20, 300,  200 }, // level 22
	{ "neptun01.pcx", 23, 33,  10, 20, 300,  200 }, // level 23
	{ "neptun01.pcx", 24, 34,  10, 20, 300,  200 }, // level 24
	{ "pluto01.pcx",  25, 35,  10, 20, 300,  200 }, // level 25
	{ "pluto01.pcx",  26, 36,  10, 20, 300,  200 }, // level 26
	{ "pluto01.pcx",  27, 37,  10, 20, 300,  200 }, // level 27
	{ "aster01.pcx",  -1, 38,  10, 90, 300,  200 }, // secret level -1
	{ "aster01.pcx",  -2, 39,  10, 90, 300,  200 }, // secret level -2
	{ "aster01.pcx",  -3, 40,  10, 90, 300,  200 }, // secret level -3
	{ "end01.pcx",   ENDING_LEVEL_NUM_OEMSHARE,  1,  23, 40, 320, 200 },   //  OEM and shareware end
	{ "end02.pcx",   ENDING_LEVEL_NUM_REGISTER,  1,  5, 5, 300, 200 },    // registered end
	{ "end01.pcx",   ENDING_LEVEL_NUM_REGISTER,  2,  23, 40, 320, 200 },  // registered end
	{ "end03.pcx",   ENDING_LEVEL_NUM_REGISTER,  3,  5, 5, 300, 200 },    // registered end
};

static grs_subcanvas_ptr create_spinning_robot_sub_canvas(grs_canvas &canvas)
{
	return gr_create_sub_canvas(canvas, rescale_x(canvas.cv_bitmap, 138), rescale_y(canvas.cv_bitmap, 55), rescale_x(canvas.cv_bitmap, 166), rescale_y(canvas.cv_bitmap, 138));
}

static std::array<char, 32> get_message_name(const char *&message, const char *const trailer)
{
	auto p = message;
	for (; *p == ' '; ++p)
	{
	}
	std::array<char, 32> result{};
	const auto e = std::prev(result.end(), sizeof(".bbm"));
	auto i = result.begin();
	char c;
	for (; (c = *p) && c != ' ' && c != '\n'; ++p)
	{
		*i++ = c;
		if (i == e)
			/* Avoid buffer overflow; this was not present in the
			 * original code.
			 */
			break;
	}
	/* This is inconsistent.  If the copy loop terminated on a newline,
	 * then `p` points to the newline and the next loop is skipped.  If
	 * the copy loop terminated on a null, the next loop is attempted,
	 * but exits immediately.  In both those cases, `p` is unchanged.
	 * If the copy loop terminated on any other character, the next loop
	 * will advance `p` to point to a null (consistent with the copy
	 * loop terminating on a null) or past the newline (inconsistent
	 * with the copy loop).
	 *
	 * This inconsistency was present in the prior version of the code,
	 * and is retained in case there exist briefings which rely on this
	 * inconsistency.
	 */
	if (c != '\n')
		while ((c = *p) && (++p, c) != '\n')		//	Get and drop eoln
		{
		}
	message = p;
	strcpy(i, trailer);
	return result;
}

constexpr const briefing_screen *get_d1_briefing_screens(const descent_hog_size size)
{
	if (size == descent_hog_size::pc_shareware_v14 || size == descent_hog_size::pc_shareware_v10)
		return D1_Briefing_screens_share;
	return D1_Briefing_screens_full;
}

// Return a pointer to the start of text for screen #screen_num.
static const char *get_briefing_message_from_text(const char *tptr, int screen_num)
{
	int cur_screen{0};
	int	ch;

	Assert(screen_num >= 0);

	while ( (*tptr != 0 ) && (screen_num != cur_screen)) {
		ch = *tptr++;
		if (ch == '$') {
			ch = *tptr++;
			if (ch == 'S')
				cur_screen = get_message_num(tptr);
		}
	}
	if (screen_num != cur_screen)
		return nullptr;
	return tptr;
}

static int redraw_messagestream(grs_canvas &canvas, const grs_font &cv_font, const msgstream &stream, const int lastcolor)
{
	const auto nextcolor{stream.color};
	if (lastcolor != nextcolor)
		gr_set_fontcolor(canvas, nextcolor, TRANSPARENCY_COLOR);
	gr_string(canvas, cv_font, stream.x + 1, stream.y, stream.ch.data());
	return nextcolor;
}

//-----------------------------------------------------------------------------
static void show_briefing_bitmap_res(grs_canvas &canvas, grs_bitmap *bmp, const bool hiresmode)
{
	const auto w = static_cast<float>(SWIDTH) / (hiresmode ? 640 : 320);
	const auto h = static_cast<float>(SHEIGHT) / (hiresmode ? 480 : 200);
	const float scale = (w < h) ? w : h;

	auto bitmap_canv = gr_create_sub_canvas(canvas, rescale_x(canvas.cv_bitmap, 220), rescale_y(canvas.cv_bitmap, 55), bmp->bm_w*scale, bmp->bm_h*scale);
	show_fullscr(*bitmap_canv, *bmp);
}

}

}

namespace dsx {
namespace {

#if DXX_BUILD_DESCENT == 2
static std::array<briefing_screen, 60> Briefing_screens{{
	{"brief03.pcx",0,3,8,8,257,177}
}}; // default=0!!!
#endif

#if DXX_BUILD_DESCENT == 1
using briefing_screen_deleter = std::default_delete<briefing_screen>;
#elif DXX_BUILD_DESCENT == 2
class briefing_screen_deleter : std::default_delete<briefing_screen>
{
	typedef std::default_delete<briefing_screen> base_deleter;
public:
	briefing_screen_deleter() = default;
	briefing_screen_deleter(base_deleter &&b) : base_deleter(std::move(b)) {}
	void operator()(briefing_screen *const p) const
	{
		if (p >= &Briefing_screens.front() && p <= &Briefing_screens.back())
			return;
		this->base_deleter::operator()(p);
	}
};
#endif

struct briefing : window
{
	enum class animating_bitmap_type : bool
	{
		loop,
		reset,
	};
	enum class door_direction : int8_t
	{
		backward = -1,
		forward = 1,
	};
	briefing(grs_canvas &src, std::unique_ptr<char[]> text) :
		window{src, 0, 0, src.cv_bitmap.bm_w, src.cv_bitmap.bm_h},
		text{std::move(text)}
	{
	}
	virtual window_event_result event_handler(const d_event &) override;
	unsigned streamcount;
	short	level_num;
	short	cur_screen{0};
	std::unique_ptr<briefing_screen, briefing_screen_deleter> screen;
	grs_main_bitmap background;
	animating_bitmap_type animating_bitmap{animating_bitmap_type::loop};
	uint8_t flashing_cursor;
	uint8_t new_screen;
	uint8_t new_page;
	door_direction door_dir{door_direction::forward};
	uint8_t door_div_count{0};
	int8_t prev_ch;
#if DXX_BUILD_DESCENT == 2
	uint8_t got_z;
	uint8_t dumb_adjust;
	uint8_t chattering;
	uint8_t line_adjustment;
	RAIIdigi_sound		hum_channel, printing_channel;
	MVESTREAM_ptr_t pMovie;
	RWops_ptr RoboFile;
#endif
#if DXX_BUILD_DESCENT == 1 && DXX_USE_SDLMIXER
	Mix_Chunk *briefing_audio{nullptr};
	int briefing_audio_channel{-1};
#endif
	std::unique_ptr<char[]>	text;
	const char	*message;
	int		text_x, text_y;
	short	tab_stop;
	fix64		start_time;
	fix64		delay_count;
	int		robot_num{0};
	grs_subcanvas_ptr	robot_canv;
	vms_angvec	robot_angles{};
	std::array<char, 32> bitmap_name;
	grs_main_bitmap  guy_bitmap;
	std::array<char, 16> background_name;
	std::array<msgstream, 2048> messagestream;
};

#if DXX_BUILD_DESCENT == 1 && DXX_USE_SDLMIXER
static void briefing_audio_stop(briefing *br)
{
	if (br->briefing_audio_channel >= 0)
	{
		Mix_HaltChannel(br->briefing_audio_channel);
		br->briefing_audio_channel = -1;
	}
	if (br->briefing_audio)
	{
		Mix_FreeChunk(br->briefing_audio);
		br->briefing_audio = nullptr;
		// Restore music volume
		songs_set_volume(CGameCfg.MusicVolume);
	}
}

static void briefing_audio_play(briefing *br, const char *filename)
{
	briefing_audio_stop(br);
	// Voiceovers only match the built-in briefings
	if (!PLAYING_BUILTIN_MISSION)
		return;
	RAIIPHYSFS_File fp{PHYSFS_openRead(filename)};
	if (!fp)
	{
		con_printf(CON_NORMAL, "D1X: briefing audio <%s> not found", filename);
		return;
	}
	const auto len{PHYSFS_fileLength(fp)};
	if (len <= 0)
		return;
	auto buf{std::make_unique<uint8_t[]>(len)};
	if (PHYSFSX_readBytes(fp, buf.get(), len) != len)
		return;
	fp.reset();
	SDL_RWops *rw = SDL_RWFromMem(buf.get(), len);
	if (!rw)
		return;
	br->briefing_audio = Mix_LoadWAV_RW(rw, 1);
	// Mix_LoadWAV_RW decodes the audio, so our buffer can be freed
	buf.reset();
	if (!br->briefing_audio)
	{
		con_printf(CON_NORMAL, "D1X: briefing audio <%s> failed to load: %s", filename, Mix_GetError());
		return;
	}
	// Lower music volume while voiceover plays
	songs_set_volume((CGameCfg.MusicVolume + 1) / 2);	// 1 would round down to silence
	br->briefing_audio_channel = Mix_PlayChannel(-1, br->briefing_audio, 0);
	con_printf(CON_NORMAL, "D1X: playing briefing audio <%s> on channel %d", filename, br->briefing_audio_channel);
}
#endif

static void briefing_init(briefing *br, short level_num)
{
	br->level_num = level_num;
	if (EMULATING_D1 && (br->level_num == 1))
		br->level_num = 0;	// for start of game stuff

	br->background_name.back() = 0;
	strncpy(br->background_name.data(), DEFAULT_BRIEFING_BKG, br->background_name.size() - 1);
	br->bitmap_name[0] = '\0';
}

//-----------------------------------------------------------------------------
//	Load Descent briefing text.
static std::unique_ptr<char[]> load_screen_text(const d_fname &filename)
{
	int have_binary{0};
	auto e = end(filename);
	auto ext = std::find(begin(filename), e, '.');
	std::unique_ptr<char[]> buf;
	if (ext == e)
		return buf;
	if (!d_stricmp(&*ext, ".txb"))
		have_binary = 1;
	
	auto tfile = PHYSFSX_openReadBuffered(filename).first;
	if (!tfile)
		return buf;

	const auto len{PHYSFS_fileLength(tfile)};
	buf = std::make_unique<char[]>(len + 1);
	PHYSFSX_readBytes(tfile, buf.get(), len);
#if DXX_BUILD_DESCENT == 1
	const auto endbuf = &buf[len];
#elif DXX_BUILD_DESCENT == 2
	const auto endbuf = std::remove(&buf[0], &buf[len], 13);
#endif
	*endbuf = 0;

	if (have_binary)
		decode_text(std::span(buf.get(), len));

	return buf;
}

#if DXX_BUILD_DESCENT == 2
static void set_briefing_fontcolor(struct briefing &br);
static int get_new_message_num(const char *&message)
{
	char *p;
	const auto num = strtoul(message, &p, 10);
	message = p + 1;
	return num;
}
#endif

static const char *get_briefing_message(const briefing *const br, int screen_num)
{
	return get_briefing_message_from_text(br->text.get(), screen_num);
}

static void init_char_pos(briefing *br, int x, int y)
{
	br->text_x = x;
	br->text_y = y;
}

// Make sure the text stays on the screen
// Return 1 if new page required
// 0 otherwise
static int check_text_pos(briefing *br)
{
	if (br->text_x > br->screen->text_ulx + br->screen->text_width)
	{
		br->text_x = br->screen->text_ulx;
		br->text_y += br->screen->text_uly;
	}

	if (br->text_y > br->screen->text_uly + br->screen->text_height)
	{
		br->new_page = 1;
		return 1;
	}

	return 0;
}

static void put_char_delay(const grs_font &cv_font, briefing *const br, const char ch)
{
	if (br->delay_count && (timer_query() < br->start_time + br->delay_count))
	{
		br->message--;		// Go back to same character
		return;
	}

	if (br->streamcount >= br->messagestream.size())
		return;
	auto &m = br->messagestream[br->streamcount++];
	m.x = br->text_x;
	m.y = br->text_y;
	m.color = *Current_color;
	m.ch[0] = ch;
	m.ch[1] = 0;

	br->prev_ch = ch;
	const auto w = gr_get_string_size(cv_font, m.ch.data()).width;
	br->text_x += w;

#if DXX_BUILD_DESCENT == 2
	if (!EMULATING_D1 && !br->chattering) {
		br->printing_channel.reset(digi_start_sound(digi_xlat_sound(sound_effect::SOUND_BRIEFING_PRINTING), F1_0, sound_pan{0x7fff}, 1, -1, -1, sound_object_none));
		br->chattering=1;
	}
#endif

	br->start_time = timer_query();
}

static void init_spinning_robot(grs_canvas &canvas, briefing &br);
[[nodiscard]]
static int load_briefing_screen(grs_canvas &, briefing *br, const char *fname);

// Process a character for the briefing,
// including special characters preceded by a '$'.
// Return 1 when page is finished, 0 otherwise
static int briefing_process_char(grs_canvas &canvas, briefing *const br)
{
	auto &game_font = *GAME_FONT;
	char ch = *br->message++;
	if (ch == '$') {
		ch = *br->message++;
#if DXX_BUILD_DESCENT == 2
		if (ch=='D') {
			br->cur_screen = DefineBriefingBox(canvas.cv_bitmap, br->message);
			br->screen.reset(&Briefing_screens[br->cur_screen]);
			init_char_pos(br, br->screen->text_ulx, br->screen->text_uly);
			br->line_adjustment=0;
			br->prev_ch = 10;                                   // read to eoln
		} else if (ch=='U') {
			br->cur_screen = get_message_num(br->message);
			br->screen.reset(&Briefing_screens[br->cur_screen]);
			init_char_pos(br, br->screen->text_ulx, br->screen->text_uly);
			br->prev_ch = 10;                                   // read to eoln
		} else
#endif
		if (ch == 'C') {
			auto cc = get_message_num(br->message) - 1;
			if (cc < 0)
				cc = 0;
			else if (std::cmp_greater(cc, Briefing_text_colors.size() - 1))
				cc = Briefing_text_colors.size() - 1;
			Current_color = &Briefing_text_colors[cc];
			br->prev_ch = 10;
		} else if (ch == 'F') {     // toggle flashing cursor
			br->flashing_cursor = !br->flashing_cursor;
			br->prev_ch = 10;
			while (*br->message++ != 10)
				;
		} else if (ch == 'T') {
			br->tab_stop = get_message_num(br->message);
			br->prev_ch = 10;							//	read to eoln
		} else if (ch == 'R') {
			br->robot_canv.reset();
#if DXX_BUILD_DESCENT == 2
			if (auto &RoboFile = br->RoboFile) {
				RoboFile.reset();
				DeInitRobotMovie(br->pMovie);
			}
#endif

			if (EMULATING_D1) {
				init_spinning_robot(canvas, *br);
				br->robot_num = get_message_num(br->message);
#if DXX_BUILD_DESCENT == 1 && DXX_USE_SDLMIXER
				{
					char audio_filename[16];
					snprintf(audio_filename, sizeof(audio_filename), "enemy%02d.wav", br->robot_num);
					briefing_audio_play(br, audio_filename);
				}
#endif
#if DXX_BUILD_DESCENT == 2
				while (*br->message++ != 10)
					;
#endif
			} else {
#if DXX_BUILD_DESCENT == 2
				std::array<char, 8> robot_name_storage{{"RBA.MVE"}};  // matt don't change this!
				const char *spinRobotName = robot_name_storage.data();
				const char robot_movie_selector_character = *br->message++;

				robot_name_storage[2] = robot_movie_selector_character; // ugly but proud
				if (robot_movie_selector_character == '9')
				{
					/* Descent 2: Vertigo level 1 `Deep Kraeg Tunnel System`
					 * references `RB9.MVE` for the robot `Fervid`.  However,
					 * there is no such MVE in the movie file.
					 * The high-resolution movie file contains `RB9.mve`.
					 * The low-resolution movie file contains `rb9.mve`.
					 */
					if (const auto m = Current_mission->extra_robot_movie.get())
					{
						if (m->resolution == movie_resolution::high)
							spinRobotName = "RB9.mve";
						else
							spinRobotName = "rb9.mve";
					}
				}
				else if (robot_movie_selector_character == '$')
				{
					/* Descent 2: Vertigo level 16 `Fold Zandura` references
					 * `RB$.MVE` for the robot `SPIKE`.  However, that MVE is
					 * only present in the high-resolution movie file.
					 * The low-resolution movie file contains `RB$.mve`.
					 */
					if (const auto m = Current_mission->extra_robot_movie.get())
					{
						if (m->resolution == movie_resolution::high)
						{
							/* High-resolution movie file contains the correct
							 * capitalization, so no change is needed.
							 */
						}
						else
							spinRobotName = "RB$.mve";
					}
				}

				if (InitRobotMovie(spinRobotName, br->pMovie))
				{
					RotateRobot(br->pMovie.get());
					set_briefing_fontcolor(*br);
				}
#endif
			}
			br->prev_ch = 10;                           // read to eoln
		}
		else if ((ch == 'N' && (br->animating_bitmap = briefing::animating_bitmap_type::loop, true)) ||
				(ch == 'O' && (br->animating_bitmap = briefing::animating_bitmap_type::reset, true)))
		{
			br->robot_canv.reset();
			br->prev_ch = 10;
			br->bitmap_name = get_message_name(br->message, "#0");
		} else if (ch=='A') {
#if DXX_BUILD_DESCENT == 2
			br->line_adjustment=1-br->line_adjustment;
#endif
		} else if (ch=='Z') {
#if DXX_BUILD_DESCENT == 2
			std::array<char, 15> fname, fnameb;
			br->got_z=1;
			br->dumb_adjust=1;
			auto p = br->message;
			const auto begin_filename{p};
			const char *separator = nullptr;
			for (char c; (c = *p) != 0 && c != '\n'; ++p)
			{
				if (c == '.' && !separator)
					separator = p;
			}
			const auto end_filename{p};
			/* This is inconsistent, but preserves the original game
			 * logic.
			 */
			if (*p != 10)
				while (*p++ != 10)    //  Get and drop eoln
					;
			br->message = p;
			/* In the original game, if a separator was not found, the
			 * game would have undefined behavior.  Define that case to
			 * mean an early return.
			 */
			if (!separator)
				return 1;
			const std::size_t idx_end_filename = std::distance(begin_filename, end_filename);
			if (idx_end_filename >= fname.size() - 1)
				return 1;
			const std::size_t idx_separator = std::distance(begin_filename, separator);
			if (idx_separator >= fnameb.size() - 6)
				return 1;
			fname[idx_end_filename] = 0;
			std::copy(begin_filename, end_filename, std::begin(fname));
			std::copy_n(begin_filename, idx_separator, std::begin(fnameb));
			std::copy_n("b.pcx", 6, std::next(std::begin(fnameb), idx_separator));
			auto &use_fname = ((HIRESMODE && PHYSFSX_exists_ignorecase(fnameb.data())) || !PHYSFSX_exists_ignorecase(fname.data()))
				? fnameb
				: fname;
			if (!load_briefing_screen(canvas, br, use_fname.data()))
				return 1;
#endif
		} else if (ch == 'B') {
			palette_array_t		temp_palette;
			const auto bitmap_name = get_message_name(br->message, ".bbm");
			br->robot_canv.reset();
			br->guy_bitmap.reset();
			const auto iff_error{iff_read_bitmap(&bitmap_name[0], br->guy_bitmap, &temp_palette)};
			assert(iff_error == iff_status_code::no_error);
#if DXX_BUILD_DESCENT == 2
			gr_remap_bitmap_good( br->guy_bitmap, temp_palette, -1, -1 );
#endif
			(void)iff_error;

			br->prev_ch = 10;
		} else if (ch == 'S') {
#if DXX_BUILD_DESCENT == 2
			br->chattering = 0;
			br->printing_channel.reset();
#endif

			br->new_screen = 1;
			return 1;
		} else if (ch == 'P') {		//	New page.
#if DXX_BUILD_DESCENT == 2
			if (!br->got_z) {
				Int3(); // Hey ryan!!!! You gotta load a screen before you start
				// printing to it! You know, $Z !!!
				if (!load_briefing_screen(canvas, br, HIRESMODE ? "end01b.pcx" : "end01.pcx"))
					return 1;
			}

			br->chattering = 0;
			br->printing_channel.reset();
#endif

			br->new_page = 1;

			while (*br->message != 10) {
				br->message++;	//	drop carriage return after special escape sequence
			}
			br->message++;
			br->prev_ch = 10;

			return 1;
		}
#if DXX_BUILD_DESCENT == 2
		else if (ch == ':') {
			br->prev_ch = 10;
			auto p = br->message;
			/* Legacy clients do not understand $: and will instead show
			 * the remainder of the line.  However, if the next two
			 * characters after $: are $F, legacy clients will treat
			 * the $F as above, toggle the flashing_cursor flag, then
			 * discard the rest of the line.  This special case allows
			 * briefing authors to hide the directive from legacy
			 * clients, but get the same state of flashing_cursor for
			 * both legacy and aware clients.  Briefing authors will
			 * likely need an additional $F nearby to balance this
			 * toggle, but no additional code here is needed to support
			 * that.
			 *
			 * The trailing colon is cosmetic, so that the compatibility
			 * $F is not directly adjacent to the directive.
			 */
			if (!strncmp(p, "$F:", 3))
			{
				br->flashing_cursor = !br->flashing_cursor;
				p += 3;
			}
			auto &rotate_robot_label = "Rebirth.rotate.robot ";
			constexpr auto rotate_robot_len = sizeof(rotate_robot_label) - 1;
			if (!strncmp(p, rotate_robot_label, rotate_robot_len))
			{
				char *p2;
				const auto id = strtoul(p + rotate_robot_len, &p2, 10);
				if (*p2 == '\n')
				{
					p = p2;
					br->robot_canv.reset();
					if (auto &RoboFile = br->RoboFile)
					{
						RoboFile.reset();
						DeInitRobotMovie(br->pMovie);
					}
					init_spinning_robot(canvas, *br);
					/* This modifies the appearance of the frame, which
					 * is unfortunate.  However, without it, all robots
					 * come out blue shifted.
					 */
					gr_use_palette_table("groupa.256");
					br->robot_num = id;
				}
			}
			else
			{
				const char *p2 = p;
				/* Suppress non-printing characters.  No need to support
				 * encodings.
				 */
				for (char c; (c = *p2) >= ' ' && c <= '~'; ++p2)
				{
				}
				con_printf(CON_VERBOSE, "warning: unknown briefing directive \"%.*s\"", DXX_ptrdiff_cast_int(p2 - p), p);
			}
			for (char c; (c = *p) && (++p, c) != '\n';)
			{
				/* Discard through newline.  On break, *p is '\0' or
				 * p[-1] is '\n'.
				 */
			}
			br->message = p;
		}
#endif
		else if (ch == '$' || ch == ';') // Print a $/;
			put_char_delay(game_font, br, ch);
	} else if (ch == '\t') {		//	Tab
		const auto &&fspacx = FSPACX();
		if (br->text_x - br->screen->text_ulx < fspacx(br->tab_stop))
			br->text_x = br->screen->text_ulx + fspacx(br->tab_stop);
	} else if ((ch == ';') && (br->prev_ch == 10)) {
		while (*br->message++ != 10)
			;
		br->prev_ch = 10;
	} else if (ch == '\\') {
		br->prev_ch = ch;
	} else if (ch == 10) {
		if (br->prev_ch != '\\') {
			br->prev_ch = ch;
#if DXX_BUILD_DESCENT == 2
			if (br->dumb_adjust)
				br->dumb_adjust--;
			else
#endif
				br->text_y += FSPACY(5)+FSPACY(5)*3/5;
			br->text_x = br->screen->text_ulx;
			if (br->text_y > br->screen->text_uly + br->screen->text_height) {
#if DXX_BUILD_DESCENT == 1
				const descent_hog_size size{PHYSFSX_fsize(descent_hog_basename)};
				auto &bs = get_d1_briefing_screens(size)[br->cur_screen];
#elif DXX_BUILD_DESCENT == 2
				auto &bs = Briefing_screens[br->cur_screen];
#endif
				if (!load_briefing_screen(canvas, br, bs.bs_name))
					return 1;
				br->text_x = br->screen->text_ulx;
				br->text_y = br->screen->text_uly;
			}
		} else {
			if (ch == 13)		//Can this happen? Above says ch==10
				Int3();
			br->prev_ch = ch;
		}
	} else {
#if DXX_BUILD_DESCENT == 2
		if (!br->got_z) {
			LevelError("briefing wrote to screen without using $Z to load a screen; loading default.");
			//Int3(); // Hey ryan!!!! You gotta load a screen before you start
			// printing to it! You know, $Z !!!
			if (!load_briefing_screen(canvas, br, HIRESMODE ? "end01b.pcx" : "end01.pcx"))
				return 1;
		}
#endif
		put_char_delay(game_font, br, ch);
	}

	return 0;
}

#if DXX_BUILD_DESCENT == 1
static void set_briefing_fontcolor()
#elif DXX_BUILD_DESCENT == 2
static void set_briefing_fontcolor(briefing &br)
#endif
{
	struct rgb
	{
		int r, g, b;
	};
	std::array<rgb, 3> colors;
	if (EMULATING_D1) {
		//green
		colors[0] = {0, 54, 0};
		//white
		colors[1] = {42, 38, 32};
		//Begin D1X addition
		//red
		colors[2] = {63, 0, 0};
	}
	else
	{
		colors[0] = {0, 40, 0};
		colors[1] = {40, 33, 35};
		colors[2] = {8, 31, 54};
	}

#if DXX_BUILD_DESCENT == 2
	if (br.RoboFile)
	{
		colors[0] = {0, 31, 0};
	}
#endif
	Briefing_text_colors[0] = gr_find_closest_color_current(colors[0].r, colors[0].g, colors[0].b);
	Briefing_text_colors[1] = gr_find_closest_color_current(colors[1].r, colors[1].g, colors[1].b);
	Briefing_text_colors[2] = gr_find_closest_color_current(colors[2].r, colors[2].g, colors[2].b);

	//blue
	Briefing_text_colors[3] = gr_find_closest_color_current( 0, 0, 54);
	//gray
	Briefing_text_colors[4] = gr_find_closest_color_current( 14, 14, 14);
	//yellow
	Briefing_text_colors[5] = gr_find_closest_color_current( 54, 54, 0);
	//purple
	Briefing_text_colors[6] = gr_find_closest_color_current( 0, 54, 54);
	//End D1X addition

	Erase_color = gr_find_closest_color_current(0, 0, 0);
}

static void flash_cursor(grs_canvas &canvas, const grs_font &cv_font, briefing *const br, const int cursor_flag)
{
	if (cursor_flag == 0)
		return;
	gr_set_fontcolor(canvas, (timer_query() % (F1_0 / 2)) > F1_0 / 4 ? *Current_color : Erase_color, TRANSPARENCY_COLOR);
	gr_string(canvas, cv_font, br->text_x, br->text_y, "_");
}

#define EXIT_DOOR_MAX   14
#define OTHER_THING_MAX 10      // Adam: This is the number of frames in your new animating thing.

//-----------------------------------------------------------------------------
static void show_animated_bitmap(grs_canvas &canvas, briefing *br)
{
#if DXX_USE_OGL
	float scale = 1.0;

	if ((static_cast<float>(SWIDTH)/320) < (static_cast<float>(SHEIGHT)/200))
		scale = (static_cast<float>(SWIDTH)/320);
	else
		scale = (static_cast<float>(SHEIGHT)/200);
#endif

	// Only plot every nth frame.
	if (br->door_div_count) {
		if (br->bitmap_name[0] != 0) {
			const auto bi = piggy_find_bitmap(br->bitmap_name);
			grs_bitmap *const bitmap_ptr = &GameBitmaps[bi];
			PIGGY_PAGE_IN( bi );
#if DXX_USE_OGL
			ogl_ubitmapm_cs(canvas, rescale_x(canvas.cv_bitmap, 220), rescale_y(canvas.cv_bitmap, 45), bitmap_ptr->bm_w * scale, bitmap_ptr->bm_h * scale, *bitmap_ptr, 255);
#else
			gr_bitmapm(canvas, rescale_x(canvas.cv_bitmap, 220), rescale_y(canvas.cv_bitmap, 45), *bitmap_ptr);
#endif
		}
		br->door_div_count--;
		return;
	}

	br->door_div_count = DOOR_DIV_INIT;

	if (br->bitmap_name[0] != 0) {
		char		*pound_signp;
		int		num, dig1, dig2;
		grs_subcanvas_ptr bitmap_canv;

		switch (br->animating_bitmap)
		{
			case briefing::animating_bitmap_type::loop:
				bitmap_canv = gr_create_sub_canvas(canvas, rescale_x(canvas.cv_bitmap, 220), rescale_y(canvas.cv_bitmap, 45), 64, 64);
				break;
			case briefing::animating_bitmap_type::reset:
				bitmap_canv = gr_create_sub_canvas(canvas, rescale_x(canvas.cv_bitmap, 220), rescale_y(canvas.cv_bitmap, 45), 94, 94);
				break; // Adam: Change here for your new animating bitmap thing. 94, 94 are bitmap size.
			default:	Int3(); // Impossible, illegal value for br->animating_bitmap_type
		}

		auto &subcanvas = *bitmap_canv.get();

		pound_signp = strchr(&br->bitmap_name[0], '#');
		Assert(pound_signp != NULL);

		dig1 = *(pound_signp+1);
		dig2 = *(pound_signp+2);
		if (dig2 == 0)
			num = dig1-'0';
		else
			num = (dig1-'0')*10 + (dig2-'0');

		switch (br->animating_bitmap)
		{
			case briefing::animating_bitmap_type::loop:
				num += static_cast<int8_t>(br->door_dir);
				if (num > EXIT_DOOR_MAX) {
					num = EXIT_DOOR_MAX;
					br->door_dir = briefing::door_direction::backward;
				} else if (num < 0) {
					num = 0;
					br->door_dir = briefing::door_direction::forward;
				}
				break;
			case briefing::animating_bitmap_type::reset:
				num++;
				if (num > OTHER_THING_MAX)
					num = 0;
				break;
		}

		Assert(num < 100);
		if (num >= 10) {
			*(pound_signp+1) = (num / 10) + '0';
			*(pound_signp+2) = (num % 10) + '0';
			*(pound_signp+3) = 0;
		} else {
			*(pound_signp+1) = (num % 10) + '0';
			*(pound_signp+2) = 0;
		}

		const auto bi = piggy_find_bitmap(br->bitmap_name);
		grs_bitmap *const bitmap_ptr = &GameBitmaps[bi];
		PIGGY_PAGE_IN( bi );
#if DXX_USE_OGL
		ogl_ubitmapm_cs(subcanvas, 0, 0, bitmap_ptr->bm_w*scale, bitmap_ptr->bm_h*scale, *bitmap_ptr, 255);
#else
		gr_bitmapm(subcanvas, 0, 0, *bitmap_ptr);
#endif

		switch (br->animating_bitmap)
		{
			case briefing::animating_bitmap_type::loop:
				if (num == EXIT_DOOR_MAX) {
					br->door_dir = briefing::door_direction::backward;
					br->door_div_count = 64;
				} else if (num == 0) {
					br->door_dir = briefing::door_direction::forward;
					br->door_div_count = 64;
				}
				break;
			case briefing::animating_bitmap_type::reset:
				break;
		}
	}
}

static void show_briefing_bitmap(grs_canvas &canvas, grs_bitmap *bmp)
{
	show_briefing_bitmap_res(canvas, bmp, HIRESMODE);
}

//-----------------------------------------------------------------------------
static void init_spinning_robot(grs_canvas &canvas, briefing &br) //(int x,int y,int w,int h)
{
	br.robot_canv = create_spinning_robot_sub_canvas(canvas);
}

static void show_spinning_robot_frame(const per_polygon_model_array<polymodel> &Polygon_models, const d_robot_info_array &Robot_info, briefing &br, const robot_id robot_num)
{
	br.robot_angles.p = br.robot_angles.b = 0;
	br.robot_angles.h += 150;

	const auto model_num = Robot_info[robot_num].model_num;
	assert(model_num != polygon_model_index::None);
	draw_model_picture(*br.robot_canv.get(), Polygon_models[model_num], br.robot_angles);
}

//-----------------------------------------------------------------------------
#define KEY_DELAY_DEFAULT       ((F1_0*20)/1000)

[[nodiscard]]
static int init_new_page(grs_canvas &canvas, briefing *br)
{
	br->new_page = 0;
	br->robot_num = -1;

	const auto r = load_briefing_screen(canvas, br, br->background_name.data());
	if (!r)
		return r;
	br->text_x = br->screen->text_ulx;
	br->text_y = br->screen->text_uly;

	br->streamcount=0;
	br->guy_bitmap.reset();

#if DXX_BUILD_DESCENT == 2
	if (auto &RoboFile = br->RoboFile)
	{
		RoboFile.reset();
		DeInitRobotMovie(br->pMovie);
	}
#endif

	br->start_time = 0;
	br->delay_count = KEY_DELAY_DEFAULT;
	return r;
}

#if DXX_BUILD_DESCENT == 2
static int DefineBriefingBox(const grs_bitmap &cv_bitmap, const char *&buf)
{
	int i{0};
	char name[20];

	const auto n = get_new_message_num (buf);

	if (n < 0 || std::cmp_greater_equal(n, Briefing_screens.size()))
		Error("Invalid briefing screen index %i", n);

	while (*buf != ' ')
	{
		name[i++]= *buf;
		++buf;
	}

	name[i]='\0';   // slap a delimiter on this guy

	strcpy (Briefing_screens[n].bs_name,name);
	Briefing_screens[n].level_num=get_new_message_num (buf);
	Briefing_screens[n].message_num=get_new_message_num (buf);
	Briefing_screens[n].text_ulx=get_new_message_num (buf);
	Briefing_screens[n].text_uly=get_new_message_num (buf);
	Briefing_screens[n].text_width=get_new_message_num (buf);
	Briefing_screens[n].text_height = get_message_num (buf);  // NOTICE!!!

	Briefing_screens[n].text_ulx = rescale_x(cv_bitmap, Briefing_screens[n].text_ulx);
	Briefing_screens[n].text_uly = rescale_y(cv_bitmap, Briefing_screens[n].text_uly);
	Briefing_screens[n].text_width = rescale_x(cv_bitmap, Briefing_screens[n].text_width);
	Briefing_screens[n].text_height = rescale_y(cv_bitmap, Briefing_screens[n].text_height);

#if DXX_USE_STEREOSCOPIC_RENDER
	if (VR_stereo != StereoFormat::None)
	{
		auto &&[vx, vy, vw, vh]{build_stereo_viewport_adjust(VR_stereo, Briefing_screens[n].text_ulx, Briefing_screens[n].text_uly, Briefing_screens[n].text_width, Briefing_screens[n].text_height)};
		Briefing_screens[n].text_ulx = vx;
		Briefing_screens[n].text_uly = vy;
		Briefing_screens[n].text_width = vw;
		Briefing_screens[n].text_height = vh;
	}
#endif

	return (n);
}
#endif

static void free_briefing_screen(briefing *br);

//	-----------------------------------------------------------------------------
//	loads a briefing screen
static int load_briefing_screen(grs_canvas &canvas, briefing *const br, const char *const fname)
{
#if DXX_BUILD_DESCENT == 1
	const descent_hog_size descent_hog_size{PHYSFSX_fsize(descent_hog_basename)};
	char forigin[PATH_MAX];
	decltype(br->background_name) fname2a;

	free_briefing_screen(br);

	snprintf(fname2a.data(), fname2a.size(), "%s", fname);
	snprintf(forigin, sizeof(forigin), "%s", PHYSFS_getRealDir(fname));
	d_strlwr(forigin);

	// check if we have a hires version of this image (not included in PC-version by default)
	// Also if this hires image comes via external AddOn pack, only apply if requested image would be loaded from descent.hog - not a seperate mission which might want to show something else.
	if (SWIDTH >= 640 && SHEIGHT >= 480 && (strstr(forigin,"descent.hog") != NULL))
	{
		const auto fb = fname2a.begin();
		auto ptr = fb;
		for (; const char c = *ptr; ++ptr)
		{
			if (c == '.')
			{
				*ptr = 0;
				break;
			}
		}
		auto &hires_pcx = "h.pcx";
		const size_t len_fname2 = std::distance(fb, ptr);
		if (len_fname2 + sizeof(hires_pcx) < fname2a.size())
		{
			strcpy(ptr, hires_pcx);
			if (!PHYSFSX_exists_ignorecase(fname2a.data()))
				snprintf(fname2a.data(), fname2a.size(), "%s", fname);
		}
	}
	br->background_name = fname2a;
	const auto fname2 = fname2a.data();

	if ((!d_stricmp(fname2, "brief02.pcx") || !d_stricmp(fname2, "brief02h.pcx")) && cheats.baldguy &&
		std::holds_alternative<std::monostate>(bald_guy_load("btexture.xxx", br->background, gr_palette)))
	{
	}
	else switch (const auto read_result{pcx_read_bitmap_or_default(fname2, br->background, gr_palette)}; read_result.index())
	{
		default:	// `default` is unreachable; all indexes are handled explicitly
			static_assert(std::variant_size_v<decltype(read_result)> == 3);
			break;
		case 0:
			[[likely]];
			break;
		case 1:
			con_printf(CON_URGENT, "%s:%u: failed to load briefing background \"%s\": PhysFS error: %s", __FILE__, __LINE__, fname2, PHYSFS_getErrorByCode(*std::get_if<1>(&read_result)));
			break;
		case 2:
			con_printf(CON_URGENT, "%s:%u: failed to load briefing background \"%s\": PCX error: %s", __FILE__, __LINE__, fname2, pcx_errormsg(*std::get_if<2>(&read_result)));
			break;
	}

	// Hack: Make sure black parts of robot are shown black
	if (MacPig && gr_palette[0].r == 63 &&
		(!d_stricmp(fname2, "brief03.pcx") || !d_stricmp(fname2, "end01.pcx") ||
		!d_stricmp(fname2, "brief03h.pcx") || !d_stricmp(fname2, "end01h.pcx")
		))
	{
		swap_0_255(br->background);
		gr_palette[0].r = gr_palette[0].g = gr_palette[0].b = 0;
		gr_palette[255].r = gr_palette[255].g = gr_palette[255].b = 63;
	}
	show_fullscr(canvas, br->background);
	gr_palette_load(gr_palette);

	set_briefing_fontcolor();

	br->screen = std::make_unique<briefing_screen>(get_d1_briefing_screens(descent_hog_size)[br->cur_screen]);
	auto text_ulx{rescale_x(canvas.cv_bitmap, br->screen->text_ulx)};
	auto text_uly{rescale_y(canvas.cv_bitmap, br->screen->text_uly)};
	auto text_width{rescale_x(canvas.cv_bitmap, br->screen->text_width)};
	auto text_height{rescale_y(canvas.cv_bitmap, br->screen->text_height)};
#if DXX_USE_STEREOSCOPIC_RENDER
	if (VR_stereo != StereoFormat::None)
	{
		auto &&[vx, vy, vw, vh]{build_stereo_viewport_adjust(VR_stereo, text_ulx, text_uly, text_width, text_height)};
		text_ulx = vx;
		text_uly = vy;
		text_width = vw;
		text_height = vh;
	}
#endif
	br->screen->text_ulx = text_ulx;
	br->screen->text_uly = text_uly;
	br->screen->text_width = text_width;
	br->screen->text_height = text_height;
	init_char_pos(br, br->screen->text_ulx, br->screen->text_uly);
#elif DXX_BUILD_DESCENT == 2
	free_briefing_screen(br);
	const auto bndata = br->background_name.data();
	if (fname != bndata)
	{
		br->background_name.back() = 0;
		strncpy(bndata, fname, br->background_name.size() - 1);
	}

	switch (const auto read_result{pcx_read_bitmap_or_default(fname, br->background, gr_palette)}; read_result.index())
	{
		default:	// `default` is unreachable; all indexes are handled explicitly
			static_assert(std::variant_size_v<decltype(read_result)> == 3);
			break;
		case 0:
			[[likely]];
			break;
		case 1:
			con_printf(CON_URGENT, "%s:%u: failed to load briefing background \"%s\": PhysFS error: %s", __FILE__, __LINE__, fname, PHYSFS_getErrorByCode(*std::get_if<1>(&read_result)));
			break;
		case 2:
			con_printf(CON_URGENT, "%s:%u: failed to load briefing background \"%s\": PCX error: %s", __FILE__, __LINE__, fname, pcx_errormsg(*std::get_if<2>(&read_result)));
			break;
	}
	show_fullscr(canvas, br->background);
	if (EMULATING_D1 && !d_stricmp(fname, "brief03.pcx")) // HACK, FIXME: D1 missions should use their own palette (PALETTE.256), but texture replacements not complete
		gr_use_palette_table("groupa.256");

	gr_palette_load(gr_palette);

	set_briefing_fontcolor(*br);

	if (EMULATING_D1)
	{
		br->got_z = 1;
		br->screen = std::make_unique<briefing_screen>(Briefing_screens[br->cur_screen]);
		auto text_ulx{rescale_x(canvas.cv_bitmap, br->screen->text_ulx)};
		auto text_uly{rescale_y(canvas.cv_bitmap, br->screen->text_uly)};
		auto text_width{rescale_x(canvas.cv_bitmap, br->screen->text_width)};
		auto text_height{rescale_y(canvas.cv_bitmap, br->screen->text_height)};
#if DXX_USE_STEREOSCOPIC_RENDER
		if (VR_stereo != StereoFormat::None)
		{
			auto &&[vx, vy, vw, vh]{build_stereo_viewport_adjust(VR_stereo, text_ulx, text_uly, text_width, text_height)};
			text_ulx = vx;
			text_uly = vy;
			text_width = vw;
			text_height = vh;
		}
#endif
		br->screen->text_ulx = text_ulx;
		br->screen->text_uly = text_uly;
		br->screen->text_width = text_width;
		br->screen->text_height = text_height;
		init_char_pos(br, br->screen->text_ulx, br->screen->text_uly);
	}

#endif
	return 1;
}

static void free_briefing_screen(briefing *br)
{
	br->background.reset();
#if DXX_BUILD_DESCENT == 1 && DXX_USE_SDLMIXER
	briefing_audio_stop(br);
#endif
#if DXX_BUILD_DESCENT == 2
	if (auto &RoboFile = br->RoboFile)
	{
		RoboFile.reset();
		DeInitRobotMovie(br->pMovie);
	}
#endif
	br->robot_canv.reset();
#if DXX_BUILD_DESCENT == 2
	br->printing_channel.reset();
#endif
	if (EMULATING_D1)
		br->screen.reset();
}

[[nodiscard]]
static int new_briefing_screen(grs_canvas &canvas, briefing *br, int first)
{
	br->new_screen = 0;
	const descent_hog_size descent_hog_size{PHYSFSX_fsize(descent_hog_basename)};
	const auto num_d1_briefing_screens = (
		(descent_hog_size == descent_hog_size::pc_shareware_v14 || descent_hog_size == descent_hog_size::pc_shareware_v10)
		? std::size(D1_Briefing_screens_share)
		: std::size(D1_Briefing_screens_full)
	);
#if DXX_BUILD_DESCENT == 1

	if (!first)
		br->cur_screen++;

	auto &&d1_briefing_screens = get_d1_briefing_screens(descent_hog_size);
	while (br->cur_screen >= 0 && std::cmp_less(br->cur_screen, num_d1_briefing_screens) && d1_briefing_screens[br->cur_screen].level_num != br->level_num)
	{
		br->cur_screen++;
		if (std::cmp_equal(br->cur_screen, num_d1_briefing_screens) && br->level_num == 0)
		{
			// Showed the pre-game briefing, now show level 1 briefing
			br->level_num++;
			br->cur_screen = 0;
		}
	}

	if (br->cur_screen < 0 || std::cmp_equal(br->cur_screen, num_d1_briefing_screens))
		return 0;		// finished

	if (!load_briefing_screen(canvas, br, d1_briefing_screens[br->cur_screen].bs_name))
		return 0;

	br->message = get_briefing_message(br, d1_briefing_screens[br->cur_screen].message_num);
#if DXX_USE_SDLMIXER
	// Ending messages also start at 1, but have no voiceovers
	if (br->level_num != ENDING_LEVEL_NUM_OEMSHARE && br->level_num != ENDING_LEVEL_NUM_REGISTER)
	{
		// Voiceovers follow the message numbers in the full table.
		// The shareware table has the same rows up to its ending.
		const auto msg_num = D1_Briefing_screens_full[br->cur_screen].message_num;
		char audio_filename[16];
		snprintf(audio_filename, sizeof(audio_filename), "brf%02d.wav", msg_num);
		briefing_audio_play(br, audio_filename);
	}
#endif
#elif DXX_BUILD_DESCENT == 2
	br->got_z = 0;

	if (EMULATING_D1)
	{
		auto &&d1_briefing_screens = get_d1_briefing_screens(descent_hog_size);
		if (!first)
			br->cur_screen++;
		else
			for (std::size_t i = 0; i < num_d1_briefing_screens; i++)
				Briefing_screens[i] = d1_briefing_screens[i];

		while (br->cur_screen >= 0 && std::cmp_less(br->cur_screen, num_d1_briefing_screens) && Briefing_screens[br->cur_screen].level_num != br->level_num)
		{
			br->cur_screen++;
			if (std::cmp_equal(br->cur_screen, num_d1_briefing_screens) && br->level_num == 0)
			{
				// Showed the pre-game briefing, now show level 1 briefing
				br->level_num++;
				br->cur_screen = 0;
			}
		}

		if (br->cur_screen < 0 || std::cmp_equal(br->cur_screen, num_d1_briefing_screens))
			return 0;		// finished

		if (!load_briefing_screen(canvas, br, Briefing_screens[br->cur_screen].bs_name))
			return 0;
	}
	else if (first)
	{
		br->cur_screen = br->level_num;
		br->screen.reset(Briefing_screens.data());
		init_char_pos(br, br->screen->text_ulx, br->screen->text_uly-(8*(1+HIRESMODE)));
	}
	else
		return 0;	// finished

	br->message = get_briefing_message(br, EMULATING_D1 ? Briefing_screens[br->cur_screen].message_num : br->cur_screen);
	br->printing_channel.reset();
	br->dumb_adjust = 0;
	br->line_adjustment = 1;
	br->chattering = 0;
	br->RoboFile = {};
#endif

	if (br->message==NULL)
		return 0;

	Current_color = &Briefing_text_colors.front();
	br->streamcount = 0;
	br->tab_stop = 0;
	br->flashing_cursor = 0;
	br->new_page = 0;
	br->start_time = 0;
	br->delay_count = KEY_DELAY_DEFAULT;
	br->robot_num = -1;
	br->bitmap_name[0] = 0;
	br->guy_bitmap.reset();
	br->prev_ch = -1;

#if DXX_BUILD_DESCENT == 2
	if (!songs_is_playing() && !br->hum_channel)
		br->hum_channel.reset(digi_start_sound(digi_xlat_sound(sound_effect::SOUND_BRIEFING_HUM), F1_0/2, sound_pan{0x7fff}, 1, -1, -1, sound_object_none));
#endif

	return 1;
}

}

//-----------------------------------------------------------------------------
window_event_result briefing::event_handler(const d_event &event)
{
	window_event_result result;

	switch (event.type)
	{
		case event_type::window_activated:
		case event_type::window_deactivated:
			key_flush();
			break;

		case event_type::mouse_button_down:
			if (event_mouse_get_button(event) == mbtn::left)
			{
				if (this->new_screen)
				{
					if (!new_briefing_screen(*grd_curcanv, this, 0))
					{
						return window_event_result::close;
					}
				}
				else if (this->new_page)
				{
					if (!init_new_page(*grd_curcanv, this))
						return window_event_result::close;
				}
				else
					this->delay_count = 0;
				return window_event_result::handled;
			}
			break;

#if DXX_MAX_BUTTONS_PER_JOYSTICK
		case event_type::joystick_button_down:
		{
			// Convert joystick button to equivalent key action
			const auto btn = event_joystick_get_button(event);
			int key = 0;
#if SDL_MAJOR_VERSION == 2
			if (btn == SDL_CONTROLLER_BUTTON_A || btn == SDL_CONTROLLER_BUTTON_START)
				key = KEY_ENTER;
			else if (btn == SDL_CONTROLLER_BUTTON_B || btn == SDL_CONTROLLER_BUTTON_BACK)
				key = KEY_ESC;
#else
			if (btn == 0)
				key = KEY_ENTER;
			else if (btn == 1)
				key = KEY_ESC;
#endif
			if (key == KEY_ESC)
				return window_event_result::close;
			if (key == KEY_ENTER)
			{
				this->delay_count = 0;
				if (this->new_screen)
				{
					if (!new_briefing_screen(*grd_curcanv, this, 0))
						return window_event_result::close;
				}
				else if (this->new_page)
				{
					if (!init_new_page(*grd_curcanv, this))
						return window_event_result::close;
				}
			}
			break;
		}
#endif

		case event_type::key_command:
		{
			int key = event_key_get(event);

			switch (key)
			{
#if DXX_BUILD_DESCENT == 1
				case KEY_ALTED + KEY_B: // B - ALTED... BALT... BALD... get it?
					cheats.baldguy = !cheats.baldguy;
					break;
#endif
				case KEY_ESC:
					return window_event_result::close;
				case KEY_SPACEBAR:
				case KEY_ENTER:
					this->delay_count = 0;
					[[fallthrough]];
				default:
					if ((result = call_default_handler(event)) != window_event_result::ignored)
						return result;
					else if (this->new_screen)
					{
						if (!new_briefing_screen(*grd_curcanv, this, 0))
						{
							return window_event_result::close;
						}
					}
					else if (this->new_page)
					{
						if (!init_new_page(*grd_curcanv, this))
							return window_event_result::close;
					}
					break;
			}
			break;
		}

		case event_type::window_draw:
		{
			auto &canvas = w_canv;

			timer_delay2(50);

			if (!(this->new_screen || this->new_page))
				while (!briefing_process_char(canvas, this) && !this->delay_count)
				{
					check_text_pos(this);
					if (this->new_page)
						break;
				}
			check_text_pos(this);

			if (this->background.bm_data)
				show_fullscr(canvas, this->background);

			if (this->guy_bitmap.bm_data)
				show_briefing_bitmap(canvas, &this->guy_bitmap);
			if (this->bitmap_name[0] != 0)
				show_animated_bitmap(canvas, this);
#if DXX_BUILD_DESCENT == 2
			if (auto pMovie = this->pMovie.get())
				RotateRobot(pMovie);
#endif
			if (this->robot_num != -1)
			{
				auto &Robot_info = LevelSharedRobotInfoState.Robot_info;
				show_spinning_robot_frame(LevelSharedPolygonModelState.Polygon_models, Robot_info, *this, static_cast<robot_id>(this->robot_num));
			}

			auto &game_font = *GAME_FONT;

			auto lastcolor = *Current_color;
			gr_set_fontcolor(canvas, lastcolor, TRANSPARENCY_COLOR);
			for (const auto b : partial_const_range(this->messagestream, this->streamcount))
				lastcolor = redraw_messagestream(canvas, game_font, b, lastcolor);

			if (this->new_page || this->new_screen)
				flash_cursor(canvas, game_font, this, this->flashing_cursor);
			else if (this->flashing_cursor)
				gr_string(canvas, game_font, this->text_x, this->text_y, "_");

#if DXX_USE_STEREOSCOPIC_RENDER
			if (VR_stereo != StereoFormat::None)
				stereo_viewport_copy(canvas, this->screen->text_ulx, this->screen->text_uly,
							this->screen->text_width, this->screen->text_height);
#endif
			break;
		}
		case event_type::window_close:
			free_briefing_screen(this);
#if DXX_BUILD_DESCENT == 2
			this->hum_channel.reset();
#endif
			break;

		default:
			break;
	}
	return window_event_result::ignored;
}

void do_briefing_screens(const d_fname &filename, int level_num)
{
	if (!*static_cast<const char *>(filename) || CGameArg.SysBench)
		return;

	auto briefing_screen_text{load_screen_text(filename)};
	if (!briefing_screen_text)
	{
		[[unlikely]];
		return;
	}

	auto br{window_create<briefing>(grd_curscreen->sc_canvas, std::move(briefing_screen_text))};
	briefing_init(br, level_num);

#if DXX_BUILD_DESCENT == 2
	if (!(EMULATING_D1 || is_SHAREWARE || is_MAC_SHARE || is_D2_OEM || !PLAYING_BUILTIN_MISSION))
		songs_stop_all();
	else
#endif
	{
		if (const auto s{songs_is_playing()}; s != song_number::briefing && s != song_number::endgame)
			songs_play_song(song_number::briefing, 1);
	}

#if DXX_BUILD_DESCENT == 1
	set_screen_mode( SCREEN_MENU );
#elif DXX_BUILD_DESCENT == 2
	// set screen correctly for robot movies
	set_screen_mode( SCREEN_MOVIE );
#endif

	gr_set_default_canvas();

	if (!new_briefing_screen(*grd_curcanv, br, 1))
	{
		window_close(br);
	}
	else
	// Stay where we are in the stack frame until briefing done
	// Too complicated otherwise
		event_process_all();
}

void do_end_briefing_screens(const d_fname &filename)
{
	int level_num_screen = Current_level_num;

	if (!*static_cast<const char *>(filename))
		return; // no filename, no ending

	if (EMULATING_D1)
	{
		song_number song;
		if (d_stricmp(filename, BIMD1_ENDING_FILE_OEM) == 0)
		{
			song = song_number::endgame;
			level_num_screen = ENDING_LEVEL_NUM_OEMSHARE;
		}
		else if (d_stricmp(filename, BIMD1_ENDING_FILE_SHARE) == 0)
		{
			song = song_number::briefing;
			level_num_screen = ENDING_LEVEL_NUM_OEMSHARE;
		}
		else
		{
			song = song_number::endgame;
			level_num_screen = ENDING_LEVEL_NUM_REGISTER;
		}
		songs_play_song(song, 1);
	}
#if DXX_BUILD_DESCENT == 2
	else if (PLAYING_BUILTIN_MISSION)
	{
		song_number song;
		if ((d_stricmp(filename, BIMD2_ENDING_FILE_OEM) == 0 && (song = song_number::title, true)) ||
			(d_stricmp(filename, BIMD2_ENDING_FILE_SHARE) == 0 && (song = song_number::endgame, true)))
		{
			songs_play_song(song, 1);
			level_num_screen = 1;
		}
	}
	else
	{
		songs_play_song(song_number::endgame, 1);
		level_num_screen = Current_mission->last_level + 1;
	}
#endif

	do_briefing_screens(filename, level_num_screen);
}

}
