/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

#include <SDL.h>
#include <cstdlib>
#include <emscripten.h>
#include <unistd.h>
#include <utility>

#include "web.h"

namespace dcx {

extern SDL_Window *g_pRebirthSDLMainWindow;

namespace {

static int Wanted_width, Wanted_height;
static bool Can_wait;

EM_ASYNC_JS(void, wait_animation_frame, (), {
	await new Promise(requestAnimationFrame);
});

EM_ASYNC_JS(void, wait_timeout, (const int milliseconds), {
	await new Promise((resolve) => setTimeout(resolve, milliseconds));
});

static void push_key_event(const Uint32 type, const int sym)
{
	SDL_Event event{};
	event.type = type;
	event.key.state = type == SDL_KEYDOWN ? SDL_PRESSED : SDL_RELEASED;
	event.key.keysym.sym = sym;
	event.key.keysym.scancode = SDL_GetScancodeFromKey(sym);
	SDL_PushEvent(&event);
}

}

web_session::web_session()
{
	Can_wait = true;
	/* SDL must not suspend the program by itself.  `SDL_SetHint` would only
	 * last until `SDL_Quit`, but there is more to clean up afterward. */
	setenv(SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0", 1);
	/* Keys in the page's text field are not for the game */
	SDL_SetHint(SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT, "#canvas");
}

web_session::~web_session()
{
	Can_wait = false;
}

void web_wait_frame()
{
	if (Can_wait)
		wait_animation_frame();
}

screen_mode web_get_page_size()
{
	return {
		static_cast<uint16_t>(EM_ASM_INT({ return Module["page"]["width"]; })),
		static_cast<uint16_t>(EM_ASM_INT({ return Module["page"]["height"]; })),
	};
}

bool web_resize_window()
{
	const auto w = std::exchange(Wanted_width, 0);
	if (!w)
		return false;
	SDL_SetWindowSize(g_pRebirthSDLMainWindow, w, Wanted_height);
	return true;
}

void web_delay(const unsigned milliseconds)
{
	if (Can_wait)
		wait_timeout(milliseconds);
}

void web_push_key(const int sym, const bool shift)
{
	if (shift)
		push_key_event(SDL_KEYDOWN, SDLK_LSHIFT);
	push_key_event(SDL_KEYDOWN, sym);
	push_key_event(SDL_KEYUP, sym);
	if (shift)
		push_key_event(SDL_KEYUP, SDLK_LSHIFT);
}

/* Replaces the one of Emscripten, which suspends the program.  This is not
 * possible when the log is closed after `main()`, and not needed as all files
 * are in memory. */
extern "C" int fsync(int)
{
	return 0;
}

extern "C" EMSCRIPTEN_KEEPALIVE void web_resize(const int width, const int height)
{
	Wanted_width = width;
	Wanted_height = height;
}

}
