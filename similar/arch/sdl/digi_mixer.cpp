/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * This is an alternate backend for the sound effect system.
 * It uses SDL_mixer to provide a more reliable playback,
 * and allow processing of multiple audio formats.
 *
 * This file is based on the original D1X arch/sdl/digi.c
 *
 *  -- MD2211 (2006-10-12)
 */

#include <algorithm>
#include <bitset>
#include <span>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <SDL.h>
#include <SDL_mixer.h>

#include "pstypes.h"
#include "dxxerror.h"
#include "sounds.h"
#include "digi.h"
#include "digi_mixer.h"
#include "digi_mixer_music.h"
#include "console.h"
#include "config.h"
#include "args.h"

#include "maths.h"
#include "piggy.h"
#include "u_mem.h"
#include <memory>
#include "compiler-cf_assert.h"
#include "d_bitset.h"
#include "d_range.h"
#include "d_sdl_audio.h"
#include "d_underlying_value.h"
#include "d_uspan.h"
#include "d_zip.h"

#define MIX_DIGI_DEBUG 0

#define DXX_FEATURE_INTERNAL_RESAMPLER (DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SDL1 || DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SOUNDBLASTER16)

namespace dcx {

namespace {

#if !((defined(__APPLE__) && defined(__MACH__)) || defined(macintosh))
constexpr std::size_t SOUND_BUFFER_SIZE{2048};
#else
constexpr std::size_t SOUND_BUFFER_SIZE{1024};
#endif

constexpr uint16_t MIX_OUTPUT_FORMAT{AUDIO_S16};
constexpr int MIX_OUTPUT_CHANNELS{2};

/* In mixer mode, always request 44Khz.  This guarantees a need to upsample,
 * but allows passing into the mixing subsystem sounds that are natively higher
 * quality, like a user's personal music collection.
 *
 * 44Khz is an integer multiple of both the Descent 1 sounds (11Khz) and the
 * Descent 2 sounds (variously, 11Khz or 22Khz), so the upsample should be
 * straightforward.
 */
constexpr auto digi_sample_rate{underlying_value(sound_sample_rate::_44k)};
enumerated_bitset<64, sound_channel> channels;

/* channel management */
static sound_channel digi_mixer_find_channel(const enumerated_bitset<64, sound_channel> &channels, const unsigned max_channels)
{
	uint8_t i{};
	for (; i < max_channels; ++i)
		if (!channels[(sound_channel{i})])
			break;
	return sound_channel{i};
}

struct RAIIMix_Chunk : public Mix_Chunk
{
	constexpr RAIIMix_Chunk() : Mix_Chunk{} {}
	~RAIIMix_Chunk()
	{
		delete [] abuf;
	}
	RAIIMix_Chunk(const RAIIMix_Chunk &) = delete;
	RAIIMix_Chunk &operator=(const RAIIMix_Chunk &) = delete;
};

static uint8_t fix2byte(const fix f)
{
	if (f >= UINT8_MAX << 8)
		/* Values greater than this would produce incorrect results if
		 * shifted and truncated.  As a special case, coerce such values
		 * to the largest representable return value.
		 */
		return UINT8_MAX;
	return f >> 8;
}

uint8_t digi_initialised;
unsigned digi_mixer_max_channels = std::size(channels);

void digi_mixer_free_channel(const int channel_num)
{
	if (const auto o = channels.valid_index(channel_num))
		channels.reset(*o);
}

struct mixdigi_loop_effect {
	std::span<const uint8_t> sample;
	sound_loop_state loop;
};

static void SDLCALL mixdigi_loop_effect_callback(int, void *const stream, const int len, void *const udata) {
	auto &effect = *static_cast<mixdigi_loop_effect *>(udata);
	std::span output{static_cast<uint8_t *>(stream), static_cast<std::size_t>(len)};
	while (!output.empty()) {
		if (effect.loop.position == effect.loop.end)
			effect.loop.position = effect.loop.begin;
		const auto count{std::min(output.size(), effect.loop.end - effect.loop.position)};
		const auto input{effect.sample.subspan(effect.loop.position, count)};
		std::ranges::copy(input, output.begin());
		effect.loop.position += count;
		output = output.subspan(count);
	}
}

static void SDLCALL mixdigi_loop_effect_done(int, void *const udata) {
	delete static_cast<mixdigi_loop_effect *>(udata);
}

}

/* Initialise audio */
int digi_mixer_init()
{
#if MIX_DIGI_DEBUG
	con_printf(CON_DEBUG, "digi_init %u (SDL_Mixer)", MAX_SOUNDS.value);
#endif
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0) Error("SDL audio initialisation failed: %s.", SDL_GetError());

#if SDL_MAJOR_VERSION == 1
	if (Mix_OpenAudio(digi_sample_rate, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, SOUND_BUFFER_SIZE))
#else
	if (Mix_OpenAudioDevice(digi_sample_rate, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, SOUND_BUFFER_SIZE, NULL, 0))
#endif
	{
		//edited on 10/05/98 by Matt Mueller - should keep running, just with no sound.
		con_printf(CON_URGENT,"\nError: Couldn't open audio: %s", SDL_GetError());
		CGameArg.SndNoSound = 1;
		return 1;
	}

	digi_mixer_max_channels = Mix_AllocateChannels(digi_mixer_max_channels);
	channels.reset();
	Mix_Pause(0);
	Mix_ChannelFinished(digi_mixer_free_channel);

	digi_initialised = 1;

	digi_mixer_set_digi_volume((CGameCfg.DigiVolume * 32768) / 8);

	return 0;
}

/* Shut down audio */
void digi_mixer_close() {
#if MIX_DIGI_DEBUG
	con_printf(CON_DEBUG, "digi_close (SDL_Mixer)");
#endif
	if (!digi_initialised) return;
	digi_initialised = 0;
	Mix_CloseAudio();
}

namespace {

#if DXX_FEATURE_INTERNAL_RESAMPLER

enum class upscale_factor : uint8_t
{
	/* The enum values must be the ratio of the destination divided by the
	 * source, because the numeric value is used to compute how much buffer
	 * space to allocate.  Do not renumber these constants.
	 */
#if DXX_BUILD_DESCENT == 2
	from_22khz_to_44khz = 2,
#endif
	from_11khz_to_44khz = 4,
};

#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SDL1
namespace emulate_sdl1 {

static unique_span<uint8_t> convert_audio(const std::span<const uint8_t> input, const std::size_t output_per_input)
{
	using output_type = int16_t;
	unique_span<uint8_t> result{input.size() * output_per_input * sizeof(output_type)};
	const auto result_span{result.span()};
	const std::span<output_type> output{reinterpret_cast<output_type *>(result_span.data()), result_span.size_bytes() / sizeof(output_type)};
	auto output_iter = output.begin();
	for (const auto input_value : input)
	{
		/* Assert that the minimum and maximum possible values in the input can
		 * be represented in the output without truncation. */
		using input_type = decltype(input)::value_type;
		constexpr int8_t convert_u8_to_s8{INT8_MIN};
		static_assert(std::in_range<output_type>(output_type{input_type{0}} + convert_u8_to_s8));
		static_assert(std::in_range<output_type>(output_type{input_type{UINT8_MAX}} + convert_u8_to_s8));
		const auto output_value = (output_type{input_value} + convert_u8_to_s8) << 8;
		const auto output_next_iter = std::next(output_iter, output_per_input);
		assert(output_iter != output.end());
		std::fill(std::exchange(output_iter, output_next_iter), output_next_iter, output_value);
	}
	assert(output_iter == output.end());
	return result;
}

}
#endif

#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SOUNDBLASTER16
namespace emulate_soundblaster16 {

/*
 * Blackman windowed-sinc filter coefficients at 1/4 bandwidth of upsampled
 * frequency. Chosen for linear phase and approximates ~10th order IIR
 *
 * MATLAB/Octave code:

	N = 51;   % Num coeffs (odd)
	B = 0.25;  % 1/4 band
	half = (N-1)/2;
	n = (-half:half); % the sample index
	% Windowed sinc
	h_ideal = 2 * B .* sinc(B*n);
	h_win = blackman(N);
	b = h_win .* h_ideal.';
	% Convert to fix point to ultimately apply to signed 16-bit data
	b_s16 = int32(round(b * (2^16 -1)));  % coeffs!

 */
constexpr std::size_t FILTER_LEN = 51;
static constexpr std::array<int32_t, FILTER_LEN> coeffs_quarterband{{
		0, 0, -7, -25, -35, 0, 94, 200, 205, 0, -395, -751, -702, 0, 1178, 2127,
		1907, 0, -3050, -5490, -5011, 0, 9275, 20326, 29311, 32767, 29311,
		20326, 9275, 0, -5011, -5490, -3050, 0, 1907, 2127, 1178, 0, -702,
		-751, -395, 0, 205, 200, 94, 0, -35, -25, -7, 0, 0
}}
#if DXX_BUILD_DESCENT == 2
,
// Coefficient set for half-band (e.g. 22050 -> 44100)
coeffs_halfband{{
		0, 0, -11, 0, 49, 0, -133, 0, 290, 0, -558, 0, 992, 0, -1666, 0, 2697, 0,
		-4313, 0, 7086, 0, -13117, 0, 41452, 65535, 41452, 0, -13117, 0, 7086, 0,
		-4313, 0, 2697, 0, -1666, 0, 992, 0, -558, 0, 290, 0, -133, 0, 49, 0, -11,
		0, 0
}}
#endif
;

// Fixed-point FIR filtering, which also multiplies the sample rate by `factor`.
//
// Conceptually, `factor - 1` zeros are added after each input sample, and then
// the filter smooths the result.  Since a zero does not contribute anything,
// only compute the products of the others.
template <std::size_t factor>
static unique_span<int16_t> filter_fir(const std::span<const uint8_t> input, const std::span<const int32_t, FILTER_LEN> coeffs, const unsigned shift)
{
	/* Input samples that affect one output sample */
	constexpr std::size_t taps = (FILTER_LEN + factor - 1) / factor;
	/* Convert to signed.  The silence before the sound avoids a special case
	 * for the first samples. */
	unique_span<int16_t> signal_storage(taps - 1 + input.size());
	const auto signal{signal_storage.get()};
	std::ranges::transform(input, std::next(signal, taps - 1), [](const uint8_t v) -> int16_t { return v + INT8_MIN; });
	unique_span<int16_t> result(input.size() * factor);
	const auto output{result.get()};
	for (std::size_t phase = 0; phase < factor; ++phase)
	{
		/* In the order of the signal */
		std::array<int32_t, taps> phase_coeffs{};
		for (std::size_t i = 0; i * factor + phase < FILTER_LEN; ++i)
			phase_coeffs[taps - 1 - i] = coeffs[i * factor + phase];
		for (std::size_t ii = 0; ii < input.size(); ++ii)
		{
			int32_t cur_output{0};  // Increase bit size for fixed point expansion
			for (std::size_t i = 0; i < taps; ++i)
				cur_output += phase_coeffs[i] * signal[ii + i];
			// Save and fit back into int16.  The filter can overshoot with loud sounds.
			output[ii * factor + phase] = static_cast<int16_t>(std::clamp<int32_t>(cur_output >> shift, INT16_MIN, INT16_MAX));
		}
	}
	return result;
}

static auto replicateChannel(const unique_span<int16_t> input_storage, const std::size_t output_per_input)
{
	const std::size_t chFactor = MIX_OUTPUT_CHANNELS;
	const auto input{input_storage.span()};
	using output_type = int16_t;
	unique_span<uint8_t> result{output_per_input * sizeof(output_type)};
	const auto output = reinterpret_cast<output_type *>(result.get());
	for (const auto ii : xrange(input.size()))
	{
		// Duplicate and interleave as many channels as needed
		std::fill_n(std::next(output, ii * chFactor), chFactor, input[ii]);
	}
	return result;
}

static auto convert_audio(const std::span<const uint8_t> input, const std::size_t output_per_input, [[maybe_unused]] const upscale_factor upFactor, const unsigned shift = 8)
{
	// We expect a 4x upscaling 11025 -> 44100
	// But maybe 2x for d2x in some cases
	// There will be some uniform amplitude loss here, but less than -3dB
	return replicateChannel(
#if DXX_BUILD_DESCENT == 2
		upFactor == upscale_factor::from_22khz_to_44khz
		? filter_fir<2>(input, coeffs_halfband, shift)
		/* Otherwise, assume upscale_factor::from_11khz_to_44khz */
		:
#endif
		filter_fir<4>(input, coeffs_quarterband, shift),
		output_per_input);
}

}
#endif
#endif

#if DXX_FEATURE_EXTERNAL_RESAMPLER_SDL_NATIVE
namespace sdl_native {

static unique_span<uint8_t> convert_audio(const sound_effect sound_idx, const std::span<const uint8_t> data, const sound_sample_rate ssfreq)
{
#ifdef __EMSCRIPTEN__
	/* In a browser, SDL needs up to 15 ms for a long sound, which is the time
	 * of a whole frame.  This filter does the same in a fraction of it.
	 * Unlike the emulation, it must not change the volume. */
	switch (ssfreq)
	{
		case sound_sample_rate::_11k:
			return emulate_soundblaster16::convert_audio(data, data.size() * underlying_value(upscale_factor::from_11khz_to_44khz) * MIX_OUTPUT_CHANNELS, upscale_factor::from_11khz_to_44khz, 7);
#if DXX_BUILD_DESCENT == 2
		case sound_sample_rate::_22k:
			return emulate_soundblaster16::convert_audio(data, data.size() * underlying_value(upscale_factor::from_22khz_to_44khz) * MIX_OUTPUT_CHANNELS, upscale_factor::from_22khz_to_44khz, 8);
#endif
		default:
			break;
	}
#endif
	const int freq{underlying_value(ssfreq)};
	SDL_AudioCVT cvt;
	if (SDL_BuildAudioCVT(&cvt, AUDIO_U8, 1, freq, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, digi_sample_rate) == -1)
	{
		con_printf(CON_URGENT, "%s:%u: SDL_BuildAudioCVT failed: sound=%u dlen=%" DXX_PRI_size_type " freq=%i out_format=%i out_channels=%i out_freq=%i", __FILE__, __LINE__, sound_idx, data.size(), freq, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, digi_sample_rate);
		return {};
	}
	if (cvt.len_mult < 1)
	{
		con_printf(CON_URGENT, "%s:%u: SDL_BuildAudioCVT requested invalid length multiplier: sound=%u dlen=%" DXX_PRI_size_type " freq=%i out_format=%i out_channels=%i out_freq=%i len_mult=%i", __FILE__, __LINE__, sound_idx, data.size(), freq, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, digi_sample_rate, cvt.len_mult);
		return {};
	}
	const std::size_t workingSize = data.size() * cvt.len_mult;
	auto cvtbuf = std::make_unique<uint8_t[]>(workingSize);
	cvt.buf = cvtbuf.get();
	cvt.len = data.size();
	memcpy(cvt.buf, data.data(), data.size());
	if (SDL_ConvertAudio(&cvt))
	{
		con_printf(CON_URGENT, "%s:%u: SDL_ConvertAudio failed: sound=%u dlen=%" DXX_PRI_size_type " freq=%i out_format=%i out_channels=%i out_freq=%i", __FILE__, __LINE__, sound_idx, data.size(), freq, MIX_OUTPUT_FORMAT, MIX_OUTPUT_CHANNELS, digi_sample_rate);
		return {};
	}
	if (const std::size_t convertedSize = cvt.len_cvt; convertedSize < workingSize)
	{
		/* The final sound required less space to store than
		 * SDL_BuildAudioCVT requested for an intermediate buffer.
		 * Allocate a new buffer just large enough for the final sound,
		 * copy the staging buffer into it, and use that new buffer as the
		 * long term storage.
		 */
		auto outbuf = std::make_unique<uint8_t[]>(convertedSize);
		memcpy(outbuf.get(), cvt.buf, convertedSize);
		return {std::move(outbuf), convertedSize};
	}
	else
	{
		/* The final sound required as much (or more) space than was
		 * requested.  If it required more, there was likely memory
		 * corruption, and that would be a bug in SDL audio conversion.
		 * Therefore, assume that this path is for when the requested space
		 * was exactly correct.  No memory can be recovered with an extra
		 * copy, so transfer the staging buffer to the output structure.
		 */
		return {std::move(cvtbuf), convertedSize};
	}
}

}
#endif

}

}

namespace dsx {

namespace {

static std::array<RAIIMix_Chunk, MAX_SOUNDS> SoundChunks;

/*
 * Play-time conversion. Performs output conversion only once per sound effect used.
 * Once the sound sample has been converted, it is cached in SoundChunks[]
 */
static void mixdigi_convert_sound(const sound_effect sound_idx, RAIIMix_Chunk &sci, const digi_sound &gs, const sound_sample_rate freq)
{
	const auto data = gs.span();
	if (data.empty())
		return;

	digi_mixer_method method = CGameArg.SndMixerMethod;
	unique_span<uint8_t> cvtbuf;
#if !DXX_FEATURE_EXTERNAL_RESAMPLER_SDL_NATIVE
	(void)sound_idx;
#endif
	switch (method)
	{
#if DXX_FEATURE_INTERNAL_RESAMPLER
#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SDL1
		case digi_mixer_method::emulate_sdl1:
#endif
#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SOUNDBLASTER16
		case digi_mixer_method::emulate_soundblaster16:
#endif
			{
				/* Only a small set of conversions are supported.  List them out
				 * explicitly instead of using division.  This also allows the
				 * conversion factor to be an `enum class`, which emphasizes its
				 * limited legal values.
				 */
				const auto upFactor = ({
					upscale_factor r;
					if (freq == sound_sample_rate::_11k)
						r = upscale_factor::from_11khz_to_44khz;
#if DXX_BUILD_DESCENT == 2
					else if (freq == sound_sample_rate::_22k)
						r = upscale_factor::from_22khz_to_44khz;
#endif
					else
						return;
					r;
					});
				const std::size_t output_per_input = underlying_value(upFactor) * MIX_OUTPUT_CHANNELS;
				switch (method)
				{
#if DXX_FEATURE_EXTERNAL_RESAMPLER_SDL_NATIVE
					case digi_mixer_method::sdl_native:
						/* This is unreachable, since the case labels of the
						 * outer switch only match emulation paths.
						 */
						return;
#endif
#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SDL1
					case digi_mixer_method::emulate_sdl1:
						cvtbuf = emulate_sdl1::convert_audio(data, output_per_input);
						break;
#endif
#if DXX_FEATURE_INTERNAL_RESAMPLER_EMULATE_SOUNDBLASTER16
					case digi_mixer_method::emulate_soundblaster16:
						cvtbuf = emulate_soundblaster16::convert_audio(data, data.size() * output_per_input, upFactor);
						break;
#endif
				}
			}
			break;
#endif
#if DXX_FEATURE_EXTERNAL_RESAMPLER_SDL_NATIVE
		case digi_mixer_method::sdl_native:
			cvtbuf = sdl_native::convert_audio(sound_idx, data, freq);
			break;
#endif
	}
	sci.alen = cvtbuf.size();
	sci.abuf = cvtbuf.release();
	sci.allocated = 1;
	sci.volume = 128; // Max volume = 128
}

static Mix_Chunk &mixdigi_convert_sound(const sound_effect i)
{
	auto &sci = SoundChunks[i];
	if (!sci.abuf)
	{
		auto &gs = GameSounds[i];
#if DXX_BUILD_DESCENT == 1
		const auto freq{gs.freq};
#elif DXX_BUILD_DESCENT == 2
		const auto freq{GameArg.SndDigiSampleRate};
#endif
		//proceed only if not converted yet
		mixdigi_convert_sound(i, sci, gs, freq);
	}
	return sci;
}

}

// Volume 0-F1_0
sound_channel digi_mixer_start_sound(sound_effect soundnum, const fix volume, const sound_pan pan, const int looping, const int loop_start, const int loop_end, sound_object *)
{
	if (!digi_initialised)
		return sound_channel::None;

	if (soundnum == sound_effect::None)
		return sound_channel::None;

	const unsigned max_channels = digi_mixer_max_channels;
	if (max_channels > channels.size())
		return sound_channel::None;
	const auto c = digi_mixer_find_channel(channels, max_channels);
	const auto channel = underlying_value(c);
	if (channel >= max_channels)
		return sound_channel::None;

	mixdigi_convert_sound(soundnum);
	auto &chunk = SoundChunks[soundnum];

	const int mix_pan = fix2byte(static_cast<fix>(pan));
#if MIX_DIGI_DEBUG
	con_printf(CON_DEBUG, "digi_start_sound %d, volume=%d, pan %d (start=%d, end=%d)", soundnum, volume, mix_pan, loop_start, loop_end);
#endif

	const int mix_loop = looping * -1;
	if (looping && chunk.alen && loop_start >= 0 && loop_end > loop_start &&
		std::cmp_less_equal(loop_end, GameSounds[soundnum].length)) {
		const auto source_length{GameSounds[soundnum].length};
		if (chunk.alen % source_length)
			Error("Converted sound %u length %u is not divisible by source length %u", static_cast<unsigned>(soundnum), static_cast<unsigned>(chunk.alen), static_cast<unsigned>(source_length));
		const auto output_per_input{chunk.alen / source_length};
		auto effect = std::make_unique<mixdigi_loop_effect>(mixdigi_loop_effect{
			.sample{chunk.abuf, chunk.alen},
			.loop{0, static_cast<std::size_t>(loop_start) * output_per_input, static_cast<std::size_t>(loop_end) * output_per_input},
		});
		if (Mix_RegisterEffect(channel, mixdigi_loop_effect_callback, mixdigi_loop_effect_done, effect.get()))
			effect.release();
	}
	Mix_SetPanning(channel, 255-mix_pan, mix_pan);
	Mix_SetDistance(channel, UINT8_MAX - fix2byte(volume));
	if (Mix_PlayChannel(channel, &chunk, mix_loop) == -1) {
		Mix_UnregisterAllEffects(channel);
		return sound_channel::None;
	}
	channels.set(c);
	return c;
}

}

namespace dcx {

void digi_mixer_set_channel_volume(const sound_channel channel, const int volume)
{
	if (!digi_initialised) return;
	Mix_SetDistance(underlying_value(channel), UINT8_MAX - fix2byte(volume));
}

void digi_mixer_set_channel_pan(const sound_channel channel, const sound_pan pan)
{
	int mix_pan = fix2byte(static_cast<fix>(pan));
	Mix_SetPanning(underlying_value(channel), 255 - mix_pan, mix_pan);
}

void digi_mixer_stop_sound(const sound_channel channel)
{
	if (!digi_initialised) return;
	const auto c = underlying_value(channel);
#if MIX_DIGI_DEBUG
	con_printf(CON_DEBUG, "%s:%u: %d", __FUNCTION__, __LINE__, c);
#endif
	Mix_HaltChannel(c);
	channels.reset(channel);
}

void digi_mixer_end_sound(const sound_channel channel)
{
	digi_mixer_stop_sound(channel);
	channels.reset(channel);
}

void digi_mixer_set_digi_volume( int dvolume )
{
	/*
	* Double-scale Mix_Volume to more closely match old pre-20a0166c Rebirth builds
	* This also preserves the (unintentionally?) more accurate percieved volume scaling of those builds
	* (e.g. perceived sound volume will match perceived midi volume more closely)
	*/
	digi_volume = dvolume;
	if (!digi_initialised) return;
	Mix_Volume(-1, fix2byte(fixmul(dvolume, dvolume)));
}

int digi_mixer_is_channel_playing(const sound_channel c)
{
	return channels[c];
}

void digi_mixer_stop_all_channels()
{
	channels = {};
	Mix_HaltChannel(-1);
}

}
