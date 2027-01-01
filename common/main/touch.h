/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

/* Touch controls of the web version, see `web/touch.js` */

#pragma once

#ifdef __EMSCRIPTEN__
#include "maths.h"

#ifdef DXX_BUILD_DESCENT
namespace dsx {

struct control_info;

/* Adds the touch controls to the other ones, before these are limited */
void touch_add_controls(control_info &Controls, fix frametime);
/* Tells the page what is on the screen now */
void touch_update_page();
/* Changes the resolution if the page has a new size */
void touch_update_resolution();

}
#endif
#endif
