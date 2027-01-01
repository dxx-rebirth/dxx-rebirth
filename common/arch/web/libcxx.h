/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */

/* Included before every file of the web version.
 *
 * In Emscripten's configuration of libc++, the iterators of `std::array` are
 * classes.  The game converts them to pointers in many places, which works
 * with libstdc++ and with libc++ on other platforms.  `std::array` is only
 * defined in headers, so this does not have to match the compiled library.
 */

#ifdef __cplusplus
#include <__config>
#undef _LIBCPP_ABI_USE_WRAP_ITER_IN_STD_ARRAY
#endif
