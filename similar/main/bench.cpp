/*
 * This file is part of the DXX-Rebirth project <https://github.com/dxx-rebirth/dxx-rebirth/>.
 * It is copyright by its individual contributors, as recorded in the
 * project's Git history.  See COPYING.txt at the top level for license
 * terms and a link to the Git history.
 */
/*
 * Benchmark: flies from the start of level 1 to the segment that is farthest
 * away.  Doors are ignored.  The time step and the random seed are fixed, so
 * that every run shows the same pictures.
 */

#include "dxxsconf.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "args.h"
#include "bench.h"
#include "console.h"
#include "game.h"
#include "gameseg.h"
#include "gameseq.h"
#include "gr.h"
#include "inferno.h"
#include "maths.h"
#include "mission.h"
#include "object.h"
#include "physfsx.h"
#include "player.h"
#include "playsave.h"
#include "segment.h"
#include "d_construct.h"
#include "d_levelstate.h"
#include "d_enumerate.h"
#if DXX_USE_OGL
#include "ogl_init.h"
#endif

namespace dsx {

namespace {

using bench_clock = std::chrono::steady_clock;

constexpr unsigned bench_warmup_frames{60};
constexpr unsigned bench_frames{1800};
constexpr unsigned bench_screenshot_interval{225};

struct bench_state
{
	std::vector<vms_vector> path;
	/* distance from the start for each point of the path */
	std::vector<double> distance;
	std::vector<float> cpu, total;
	bench_clock::time_point begin;
#if DXX_USE_OGL && DXX_USE_GLES_SHIM
	gles_shim::statistics drawing{};
#endif
	unsigned frame{};
	bool running{};
};

static bench_state Bench;

static void bench_create_path()
{
	const auto &vcsegptr = LevelSharedSegmentState.get_segments().vcptr;
	const auto &vcvertptr = LevelSharedSegmentState.get_vertex_state().get_vertices().vcptr;
	const auto start = ConsoleObject->segnum;
	std::vector<segnum_t> previous(MAX_SEGMENTS, segment_none), queue{start};
	previous[start] = start;
	for (std::size_t i = 0; i < queue.size(); ++i)
		for (const auto child : vcsegptr(queue[i])->shared_segment::children)
			if (IS_CHILD(child) && previous[child] == segment_none)
			{
				previous[child] = queue[i];
				queue.emplace_back(child);
			}
	std::vector<segnum_t> segs{queue.back()};
	while (segs.back() != start)
		segs.emplace_back(previous[segs.back()]);
	std::ranges::reverse(segs);
	auto &path = Bench.path;
	path = {ConsoleObject->pos};
	for (std::size_t i = 0; i + 1 < segs.size(); ++i)
	{
		const shared_segment &seg = vcsegptr(segs[i]), &next = vcsegptr(segs[i + 1]);
		if (i)
			path.emplace_back(compute_segment_center(vcvertptr, seg));
		for (auto &&[side, child] : enumerate(seg.children))
			if (child == segs[i + 1])
			{
				path.emplace_back(compute_center_point_on_side(vcvertptr, seg, side));
				break;
			}
		if (i + 2 == segs.size())
			path.emplace_back(compute_segment_center(vcvertptr, next));
	}
	auto &distance = Bench.distance;
	distance = {0};
	for (std::size_t i = 1; i < path.size(); ++i)
		distance.emplace_back(distance.back() + f2fl(vm_vec_dist(path[i], path[i - 1])));
}

static vms_vector bench_position(const double d)
{
	const auto &distance = Bench.distance;
	const auto i = std::clamp<std::size_t>(std::ranges::upper_bound(distance, d) - distance.begin(), 1, distance.size() - 1);
	const auto length = distance[i] - distance[i - 1];
	const auto part = length > 0 ? std::clamp((d - distance[i - 1]) / length, 0., 1.) : 1.;
	const auto &a = Bench.path[i - 1], &b = Bench.path[i];
	return {
		.x = a.x + static_cast<fix>((b.x - a.x) * part),
		.y = a.y + static_cast<fix>((b.y - a.y) * part),
		.z = a.z + static_cast<fix>((b.z - a.z) * part),
	};
}

static void bench_print(const char *const name, std::vector<float> &times)
{
	if (times.empty())
		return;
	std::ranges::sort(times);
	double sum{};
	for (const auto t : times)
		sum += t;
	std::printf("bench: %s: average %.3f ms, median %.3f ms, 95%% %.3f ms, maximum %.3f ms\n", name, sum / times.size(), times[times.size() / 2], times[times.size() * 95 / 100], times.back());
}

#if DXX_USE_OGL
static void bench_screenshot()
{
	const unsigned w = SWIDTH, h = SHEIGHT;
	std::vector<uint8_t> rgba(w * h * 4), rgb;
	glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
	rgb.reserve(w * h * 3);
	for (unsigned y = h; y--;)
		for (unsigned x = 0; x < w; ++x)
		{
			const auto p = &rgba[(y * w + x) * 4];
			rgb.insert(rgb.end(), p, p + 3);
		}
	char name[32];
	std::snprintf(name, sizeof(name), "bench-%04u.ppm", Bench.frame);
	if (const auto file = PHYSFSX_openWriteBuffered(name).first)
	{
		char header[32];
		PHYSFSX_writeBytes(file, header, std::snprintf(header, sizeof(header), "P6 %u %u 255\n", w, h));
		PHYSFSX_writeBytes(file, rgb.data(), rgb.size());
	}
}
#endif

}

void bench_start()
{
	new_player_config();
	PlayerCfg.SPGameplayOptions.AutosaveInterval = {};
	InterfaceUniqueState.PilotName = "bench";
#if DXX_BUILD_DESCENT == 1
	const mission_entry_predicate mission{D1_MISSION_FILENAME};
#elif DXX_BUILD_DESCENT == 2
	const mission_entry_predicate mission{PHYSFS_exists(d2demo_hog_basename) ? "d2demo" : FULL_MISSION_FILENAME, false, {}};
#endif
	if (const auto error = load_mission_by_name(mission, mission_name_type::guess))
	{
		con_printf(CON_URGENT, "bench: %s", error);
		return;
	}
	d_srand(1);
	StartNewGame(1);
	cheats.robotfiringsuspended = 1;
	d_srand(1);
	bench_create_path();
	Bench.running = true;
}

void bench_begin_frame()
{
	if (!Bench.running)
		return;
	const auto now = bench_clock::now();
	if (Bench.frame > bench_warmup_frames)
		Bench.total.emplace_back(std::chrono::duration<float, std::milli>(now - Bench.begin).count());
	Bench.begin = now;
	const auto length = Bench.distance.back();
	const auto d = length * Bench.frame / bench_frames;
	auto &Objects = LevelUniqueObjectState.Objects;
	const auto &&player = Objects.vmptridx(ConsoleObject);
	player->pos = bench_position(d);
	player->mtype.phys_info.velocity = {};
	player->mtype.phys_info.rotvel = {};
	const auto ahead = bench_position(std::min(d + 25, length));
	vms_vector direction;
	if (vm_vec_normalized_dir(direction, ahead, player->pos) > F1_0)
		reconstruct_at(player->orient, vm_vector_to_matrix, direction);
	update_object_seg(Objects.vmptr, LevelSharedSegmentState, LevelUniqueSegmentState, player);
	/* Fire now and then */
	Controls.state.fire_primary = Bench.frame % 120 < 40;
}

void bench_end_frame()
{
	if (!Bench.running)
		return;
#if DXX_USE_OGL && DXX_USE_GLES_SHIM
	gles_shim::flush();
	const auto drawing = gles_shim::take_statistics();
	if (Bench.frame >= bench_warmup_frames)
	{
		Bench.drawing.calls += drawing.calls;
		Bench.drawing.draws += drawing.draws;
		Bench.drawing.vertices += drawing.vertices;
	}
#endif
	if (Bench.frame >= bench_warmup_frames)
		Bench.cpu.emplace_back(std::chrono::duration<float, std::milli>(bench_clock::now() - Bench.begin).count());
#if DXX_USE_OGL
	if (CGameArg.SysBenchScreenshots && Bench.frame % bench_screenshot_interval == 0)
		bench_screenshot();
#endif
	if (Bench.frame++ < bench_frames)
		return;
	Bench.running = false;
	std::printf("bench: %u frames, %ux%u\n", bench_frames - bench_warmup_frames, static_cast<unsigned>(SWIDTH), static_cast<unsigned>(SHEIGHT));
	bench_print("game and drawing", Bench.cpu);
	bench_print("whole frame", Bench.total);
#if DXX_USE_OGL && DXX_USE_GLES_SHIM
	constexpr double frames{bench_frames - bench_warmup_frames};
	std::printf("bench: drawing: %.0f polygons and lines in %.0f draw calls, %.0f vertices per frame\n", Bench.drawing.calls / frames, Bench.drawing.draws / frames, Bench.drawing.vertices / frames);
#endif
	std::puts("bench: done");
	std::fflush(stdout);
#ifndef __EMSCRIPTEN__
	std::_Exit(0);
#endif
}

}
