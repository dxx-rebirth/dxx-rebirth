/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

/* The web version's connection to the page, see `web/page.js`.
 *
 * The functions that wait suspend the whole program with JavaScript Promise
 * Integration (JSPI), so that the browser can do its work.  The page can call
 * exported functions while the program is suspended.  They must only remember
 * something or add an SDL event, and never run parts of the game.
 */

#pragma once

#ifdef __EMSCRIPTEN__
#include "gr.h"

namespace dcx {

/* What is on the screen.  Keep in sync with `web/touch.js`. */
enum class web_screen : int
{
	menu,
	game,
	map,
	/* a menu with an active text field */
	text,
};

/* Create this in `main()` before SDL is initialized.  What runs after `main()`
 * can't wait anymore: JSPI only suspends functions that were called by it. */
struct web_session
{
	web_session();
	~web_session();
	web_session(const web_session &) = delete;
	web_session &operator=(const web_session &) = delete;
};
/* Until the browser is about to show the next picture */
void web_wait_frame();
/* The size that the page wants for the picture */
screen_mode web_get_page_size();
/* If the page has a new size for the picture, changes the size of the window
 * and returns true */
bool web_resize_window();
void web_delay(unsigned milliseconds);
/* Adds a key press and its release.  `sym` is an SDLK_* */
void web_push_key(int sym, bool shift = false);

}

#endif
