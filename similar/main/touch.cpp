/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Touch controls of the web version.  The page calls the exported functions
 * while the game waits, so these only remember what happened.
 */

#include "dxxsconf.h"
#ifdef __EMSCRIPTEN__
#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <SDL.h>
#include <emscripten.h>

#include "automap.h"
#include "d_levelstate.h"
#include "endlevel.h"
#include "game.h"
#include "gr.h"
#include "inferno.h"
#include "kconfig.h"
#include "newmenu.h"
#include "player.h"
#include "robot.h"
#include "screens.h"
#include "segment.h"
#include "touch.h"
#include "web.h"
#include "window.h"

namespace dsx {

namespace {

/* Keep in sync with `web/touch.js` */
enum class button : unsigned
{
	fire_primary,
	fire_secondary,
	flare,
	bomb,
	slide_up,
	slide_down,
	bank_left,
	bank_right,
	next_primary,
	next_secondary,
	map,
	afterburner,
	headlight,
	count,
};

struct button_event
{
	button which;
	bool down;
};

/* A quick drag turns the ship as fast as it can for a while.  Limited, or it
 * would still turn long after the finger stopped.
 */
constexpr float max_pending_turn{.3f};

static std::vector<button_event> Events;
static float Stick_x, Stick_y;
/* Seconds of turning at full speed */
static float Turn_x, Turn_y;
static web_screen Screen;
static bool Text_changed;
static std::string Text;

EM_JS(void, page_set_screen, (const int screen, const int controls, const char *const text, const int length), {
	Module["page"]["setScreen"](screen, controls, UTF8ToString(text), length);
});

static uint8_t &button_state(control_info &Controls, const button b)
{
	auto &state = Controls.state;
	switch (b)
	{
		case button::fire_primary:
		default:
			return state.fire_primary;
		case button::fire_secondary:
			return state.fire_secondary;
		case button::flare:
			return state.fire_flare;
		case button::bomb:
			return state.drop_bomb;
		case button::slide_up:
			return state.btn_slide_up;
		case button::slide_down:
			return state.btn_slide_down;
		case button::bank_left:
			return state.btn_bank_left;
		case button::bank_right:
			return state.btn_bank_right;
		case button::next_primary:
			return state.cycle_primary;
		case button::next_secondary:
			return state.cycle_secondary;
		case button::map:
			return state.automap;
#if DXX_BUILD_DESCENT == 2
		case button::afterburner:
			return state.afterburner;
		case button::headlight:
			return state.headlight;
#endif
	}
}

/* The game resets these itself after it has handled them */
static bool is_single_action(const button b)
{
	switch (b)
	{
		case button::flare:
		case button::bomb:
		case button::next_primary:
		case button::next_secondary:
		case button::map:
		case button::headlight:
			return true;
		default:
			return false;
	}
}

static fix take_turn(float &pending, const fix frametime)
{
	const auto limit = f2fl(frametime);
	const auto now = std::clamp(pending, -limit, limit);
	pending = std::clamp(pending - now, -max_pending_turn, max_pending_turn);
	return fl2f(now);
}

static newmenu_item *find_active_text_field(window *const front)
{
	const auto menu = dynamic_cast<newmenu *>(front);
	if (!menu || menu->citem < 0 || std::cmp_greater_equal(menu->citem, menu->items.size()))
		return nullptr;
	auto &item = *std::next(menu->items.begin(), menu->citem);
	if (item.type == nm_type::input || (item.type == nm_type::input_menu && item.imenu().group == 1))
		return &item;
	return nullptr;
}

static void set_text(newmenu_item &item)
{
	const auto im = item.input_or_menu();
	const std::size_t size = im->text_len;
	std::size_t n{};
	for (char c : Text)
	{
		/* Like the keyboard input of `newmenu` */
		if (n < size && c >= ' ' && c < 127 && (char_allowed(c, im->allowed_chars) || (c == ' ' && char_allowed(c = '_', im->allowed_chars))))
			item.text[n++] = c;
	}
	item.text[n] = 0;
	item.value = n;
}

}

void touch_add_controls(control_info &Controls, const fix frametime)
{
	std::bitset<static_cast<std::size_t>(button::count)> pressed;
	std::size_t handled{};
	for (const auto [which, down] : Events)
	{
		const auto i = static_cast<std::size_t>(which);
		/* A short tap must be seen by the game, so release it in the next
		 * frame. */
		if (!down && pressed[i])
			break;
		++handled;
		if (down)
			pressed[i] = true;
		if (down || !is_single_action(which))
			button_state(Controls, which) = down;
	}
	Events.erase(Events.begin(), Events.begin() + handled);

	Controls.forward_thrust_time += fl2f(Stick_y * f2fl(frametime));
	Controls.sideways_thrust_time += fl2f(Stick_x * f2fl(frametime));
	/* Unlike for the heading, half of the time is the limit of the pitch
	 * without the cheat or option that unlocks it. */
	Controls.heading_time += take_turn(Turn_x, frametime);
	Controls.pitch_time += take_turn(Turn_y, frametime / 2);
}

void touch_update_page()
{
	const auto front = window_get_front();
	auto screen = web_screen::menu;
	newmenu_item *text_field{};
	if (front && front == Game_wind)
	{
		/* After the ship was destroyed, the game waits for any button */
		if (Endlevel_sequence == endlevel_sequence::off && Player_dead_state != player_dead_state::exploded)
			screen = web_screen::game;
	}
	else if (Automap_active)
		screen = web_screen::map;
	else if ((text_field = find_active_text_field(front)))
	{
		screen = web_screen::text;
		if (std::exchange(Text_changed, false))
			set_text(*text_field);
	}
	/* What the ship has, so that the page only shows buttons that work */
	int controls{};
#if DXX_BUILD_DESCENT == 2
	if (screen == web_screen::game)
	{
		auto &Objects = LevelUniqueObjectState.Objects;
		auto &vmobjptr = Objects.vmptr;
		const auto flags = get_local_plrobj().ctype.player_info.powerup_flags;
		controls = (+(flags & player_flag::afterburner) ? 1 : 0) | (+(flags & player_flag::headlight) ? 2 : 0) | 4;
	}
#endif
	static int last_controls{-1};
	static const newmenu_item *last_text_field;
	if (Screen == screen && last_controls == controls && last_text_field == text_field)
		return;
	if (Screen != screen)
	{
		Events.clear();
		Turn_x = Turn_y = 0;
	}
	Screen = screen;
	last_controls = controls;
	last_text_field = text_field;
	Text_changed = false;
	page_set_screen(static_cast<int>(screen), controls, text_field ? text_field->text : "", text_field ? text_field->input_or_menu()->text_len : 0);
}

void touch_update_resolution()
{
	if (!web_resize_window())
		return;
	gr_set_mode_from_window_size();
	Game_screen_mode = grd_curscreen->get_screen_mode();
	newmenu_free_background();
	/* The data of the cockpit may not be loaded before */
	if (!Game_wind)
		return;
	/* Like `standard_handler` for changing to fullscreen */
	const auto sm = std::exchange(Screen_mode, SCREEN_GAME);
	init_cockpit();
	Screen_mode = sm;
	reset_cockpit();
}

extern "C" {

/* Both from -1 to 1, right and forward */
EMSCRIPTEN_KEEPALIVE void web_stick(const float x, const float y)
{
	Stick_x = x;
	Stick_y = y;
}

/* In seconds of turning at full speed, right and up */
EMSCRIPTEN_KEEPALIVE void web_turn(const float x, const float y)
{
	Turn_x += x;
	Turn_y += y;
}

EMSCRIPTEN_KEEPALIVE void web_button(const unsigned which, const int down)
{
	if (which < static_cast<unsigned>(button::count))
		Events.push_back({static_cast<button>(which), !!down});
}

/* Presses a key that does not depend on the player's settings */
EMSCRIPTEN_KEEPALIVE void web_key(const int which)
{
	switch (which)
	{
		case 0:
			web_push_key(SDLK_ESCAPE);
			break;
		case 1:
			web_push_key(SDLK_RETURN);
			break;
		case 2:
			/* the Guide-Bot's menu */
			web_push_key(SDLK_F4, true);
			break;
	}
}

/* The page was hidden, or the browser released the mouse */
EMSCRIPTEN_KEEPALIVE void web_pause()
{
	if (Screen == web_screen::game)
		web_push_key(SDLK_PAUSE);
}

EMSCRIPTEN_KEEPALIVE void web_text(const char *const text)
{
	Text = text;
	Text_changed = true;
}

}

}
#endif
