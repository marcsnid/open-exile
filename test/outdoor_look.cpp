#include <cstdlib>
#include <vector>

#include "catch.hpp"
#include "universe/universe.hpp"
#include "game/boe.specials.hpp"

namespace {
struct outdoor_look_call {
	eSpecCtx mode;
	eSpecCtxType type;
	spec_num_t spec;
	location where;
};

std::vector<outdoor_look_call> outdoor_look_calls;
}

bool adjacent(location p1, location p2) {
	return std::abs(p1.x - p2.x) <= 1 && std::abs(p1.y - p2.y) <= 1;
}

void run_special(eSpecCtx which_mode, eSpecCtxType which_type, spec_num_t start_spec,
	location spec_loc, short*, short*, bool*) {
	outdoor_look_calls.push_back({which_mode, which_type, start_spec, spec_loc});
}

TEST_CASE("Outdoor look specials run only for adjacent spaces") {
	outdoor_look_calls.clear();
	std::vector<spec_loc_t> specials = {
		spec_loc_t(11,11,7),
		spec_loc_t(20,20,8)
	};

	run_outdoor_look_special(loc(11,11),loc(10,10),specials);
	REQUIRE(outdoor_look_calls.size() == 1);
	CHECK(outdoor_look_calls[0].mode == eSpecCtx::OUT_LOOK);
	CHECK(outdoor_look_calls[0].type == eSpecCtxType::OUTDOOR);
	CHECK(outdoor_look_calls[0].spec == 7);
	CHECK(outdoor_look_calls[0].where == loc(11,11));

	run_outdoor_look_special(loc(20,20),loc(10,10),specials);
	CHECK(outdoor_look_calls.size() == 1);
}
