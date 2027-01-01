#pragma once

#include <deque>
#include <vector>
#include "dxxsconf.h"
#include "fwd-segment.h"
#include "fwd-robot.h"
#include "objnum.h"
#include <array>

constexpr std::integral_constant<unsigned, 500> MAX_RENDER_SEGS{};

struct rect
{
	short left,top,right,bot;
};

namespace dcx {

struct render_state_t
{
	struct per_segment_state_t
	{
		struct distant_object
		{
			objnum_t objnum;
		};
		std::vector<distant_object> objects;
		uint16_t Seg_depth{0};		//depth for this seg in Render_list
		bool processed = false;		//whether this entry has been processed
		rect render_window;
	};
	/* Drawing a level looks up segments thousands of times per frame.  A hash
	 * table, which was built again for each frame, took more time than
	 * anything else. */
	class segment_state_map
	{
		/* Position in `states`, plus 1 */
		std::array<uint16_t, MAX_SEGMENTS> positions{};
		/* References to elements stay valid when there are new ones.  Elements
		 * are used again for the next frame, with the memory of `objects`. */
		std::deque<per_segment_state_t> states;
		std::size_t used{};
	public:
		void clear()
		{
			positions = {};
			used = 0;
		}
		per_segment_state_t &operator[](const segnum_t segnum)
		{
			auto &position = positions[segnum];
			if (!position)
			{
				if (used == states.size())
					states.emplace_back().objects.reserve(16);
				else
				{
					auto &s = states[used];
					s.objects.clear();
					s.Seg_depth = 0;
					s.processed = false;
					s.render_window = {};
				}
				position = ++used;
			}
			return states[position - 1];
		}
	};
	unsigned N_render_segs{0};
	std::array<segnum_t, MAX_RENDER_SEGS> Render_list;
	std::array<short, MAX_SEGMENTS> render_pos;	//where in render_list does this segment appear?
	segment_state_map render_seg_map;
};

}

#ifdef DXX_BUILD_DESCENT
namespace dsx {
#if DXX_BUILD_DESCENT == 1
#define set_dynamic_light(Robot_info, render)	set_dynamic_light(render)
#elif DXX_BUILD_DESCENT == 2
#undef set_dynamic_light
#endif
void set_dynamic_light(const d_robot_info_array &, render_state_t &);
}
#endif
