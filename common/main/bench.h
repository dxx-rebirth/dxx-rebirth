/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/* Benchmark, see `-bench`: flies through level 1 with a fixed time step,
 * and prints how long the frames took.
 */
#pragma once

#ifdef DXX_BUILD_DESCENT
namespace dsx {

/* Load the built-in mission and start level 1.  Call instead of opening the
 * main menu.
 */
void bench_start();
/* Call at the start of each frame of the game.  Moves the player. */
void bench_begin_frame();
/* Call when everything is drawn, before the buffers are swapped. */
void bench_end_frame();

}
#endif
