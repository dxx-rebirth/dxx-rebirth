/*
 * Portions of this file are copyright Rebirth contributors and licensed as
 * described in COPYING.txt.
 * See COPYING.txt for license details.
 */

#pragma once
#include <cstddef>
#include <SDL_audio.h>

namespace dcx {

struct sound_loop_state {
	std::size_t position{};
	std::size_t begin{};
	std::size_t end{};
};

constexpr sound_loop_state make_sound_loop_state(const std::size_t sample_count, const int loop_start, const int loop_end) {
	if (loop_start >= 0 && loop_end > loop_start && static_cast<std::size_t>(loop_end) <= sample_count)
		return {0, static_cast<std::size_t>(loop_start), static_cast<std::size_t>(loop_end)};
	return {0, 0, sample_count};
}

struct RAII_SDL_LockAudio
{
	RAII_SDL_LockAudio()
	{
		SDL_LockAudio();
	}
	~RAII_SDL_LockAudio()
	{
		SDL_UnlockAudio();
	}
	RAII_SDL_LockAudio(const RAII_SDL_LockAudio &) = delete;
	RAII_SDL_LockAudio &operator=(const RAII_SDL_LockAudio &) = delete;
};

}
