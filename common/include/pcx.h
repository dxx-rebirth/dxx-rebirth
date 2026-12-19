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
COPYRIGHT 1993-1998 PARALLAX SOFTWARE CORPORATION.  ALL RIGHTS RESERVED.
*/
/*
 *
 * Routines to read/write pcx images.
 *
 */

#pragma once

#include <variant>
#include "pstypes.h"
#include "dxxsconf.h"
#include "dsx-ns.h"
#include "fwd-gr.h"
#include <physfs.h>

namespace dcx {
struct palette_array_t;

enum class pcx_result
{
	success,
	error_load_surface,
	error_file_too_large,
	error_wrong_version,
	error_no_palette,
	error_memory,
	/* if DXX_BUILD_DESCENT == 1 */
	error_empty_file,
	/* endif */
};

using pcx_read_result = std::variant<std::monostate, PHYSFS_ErrorCode, pcx_result>;

/* Call `pcx_read_bitmap` and return its `pcx_read_result`.
 * - If `pcx_read_bitmap` succeeds, then same post-conditions as `pcx_read_bitmap`.
 * - If `pcx_read_bitmap` fails, then `bmp` and `palette` are initialized to be
 *   a 640x480 black image with a white border.  This allows callers to show
 *   the bitmap unconditionally and have a well-defined, though basic, image.
 *   The return value reports the failure from `pcx_read_bitmap`, since some
 *   callers may want to report the failure to load the intended PCX, then fall
 *   back to the built-in image.
 */
pcx_read_result pcx_read_bitmap_or_default(const char * filename, grs_main_bitmap &bmp, palette_array_t &palette);

// Writes the bitmap bmp to filename, using palette. Returns error code.

#if !DXX_USE_OGL && DXX_USE_SCREENSHOT_FORMAT_LEGACY
unsigned pcx_write_bitmap(PHYSFS_File *, const grs_bitmap *bmp, palette_array_t &palette);
#endif

const char *pcx_errormsg(pcx_result error_number);

}

#ifdef DXX_BUILD_DESCENT
#if DXX_BUILD_DESCENT == 1
namespace dsx {
// Load bitmap for little-known 'baldguy' cheat.
[[nodiscard]]
pcx_read_result bald_guy_load(const char *filename, grs_main_bitmap &bmp, palette_array_t &palette);
}
#endif
#endif
