/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 *
 * SDL library timer functions
 *
 */

#include <chrono>
#include <SDL.h>

#include "fwd-game.h"
#include "maths.h"
#include "timer.h"
#include "config.h"
#include "game.h"
#include "multi.h"
#include "web.h"

namespace dcx {

static fix64 F64_RunTime = 0;

fix64 timer_update()
{
	/* Whole milliseconds are not enough: at 144 Hz, they let the length of
	 * the frames alternate between 6 and 7. */
	using clock = std::chrono::steady_clock;
	static const auto start = clock::now();
	const auto elapsed = clock::now() - start;
	const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(elapsed);
	const auto rest = std::chrono::duration_cast<std::chrono::microseconds>(elapsed - seconds);
	F64_RunTime = seconds.count() * F1_0 + rest.count() * F1_0 / 1000000;
	return F64_RunTime;
}

fix64 timer_query(void)
{
	return (F64_RunTime);
}

void timer_delay_ms(unsigned milliseconds)
{
#ifdef __EMSCRIPTEN__
	web_delay(milliseconds);
#else
	SDL_Delay(milliseconds);
#endif
}

// Replacement for timer_delay which considers calc time the program needs between frames (not reentrant)
void timer_delay_bound(const unsigned caller_bound)
{
#ifdef __EMSCRIPTEN__
	/* Every frame already waits until the browser wants the next one */
	(void)caller_bound;
#else
	static uint32_t FrameStart;

	uint32_t start = FrameStart;
	const auto multiplayer{+(Game_mode & GM_MULTI)};
	const auto vsync{CGameCfg.VSync};
	const auto bound = vsync ? 1000u / MAXIMUM_FPS : caller_bound;
	for (;;)
	{
		const uint32_t tv_now = SDL_GetTicks();
		if (multiplayer)
			multi_do_frame(); // during long wait, keep packets flowing
		if (unlikely(start > tv_now))
			start = tv_now;
		const auto passed = tv_now - start;
		if (passed >= bound)
		{
			FrameStart = tv_now;
			break;
		}
		if (!vsync)
			SDL_Delay(multiplayer ? 1 : bound - passed);
	}
#endif
}

}
