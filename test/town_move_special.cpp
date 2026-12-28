#include "catch.hpp"
#include "game/boe.town_move_special.hpp"

TEST_CASE("Town move specials on blocked tiles") {
	cSpecial spec;

	SECTION("Blocked non-legacy tile runs the special") {
		CHECK(should_run_town_move_special(true, false, eTerSpec::NONE, spec, false, false));
	}

	SECTION("Blocked legacy tile does not run the special") {
		CHECK_FALSE(should_run_town_move_special(true, true, eTerSpec::NONE, spec, false, false));
	}

	SECTION("Unblocked legacy tile runs the special") {
		CHECK(should_run_town_move_special(false, true, eTerSpec::NONE, spec, false, false));
	}

	SECTION("Change-when-step-on terrain still runs the special when blocked") {
		CHECK(should_run_town_move_special(true, true, eTerSpec::CHANGE_WHEN_STEP_ON, spec, false, false));
	}

	SECTION("Call-special terrain still runs the special when blocked") {
		CHECK(should_run_town_move_special(true, true, eTerSpec::CALL_SPECIAL, spec, false, false));
	}

	SECTION("CANT_ENTER with ex2a still runs the special when blocked") {
		spec.type = eSpecType::CANT_ENTER;
		spec.ex2a = 1;
		CHECK(should_run_town_move_special(true, true, eTerSpec::NONE, spec, false, false));
	}

	SECTION("CANT_ENTER without ex2a does not run the special when blocked") {
		spec.type = eSpecType::CANT_ENTER;
		spec.ex2a = 0;
		CHECK_FALSE(should_run_town_move_special(true, true, eTerSpec::NONE, spec, false, false));
	}

	SECTION("Legacy boat-over terrain does not run the special when blocked") {
		CHECK_FALSE(should_run_town_move_special(true, true, eTerSpec::NONE, spec, true, true));
	}
}
