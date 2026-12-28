#ifndef BOE_TOWN_MOVE_SPECIAL_HPP
#define BOE_TOWN_MOVE_SPECIAL_HPP

#include "scenario/special.hpp"
#include "scenario/terrain_abilities.hpp"

inline bool should_run_town_move_special(bool blocked, bool is_legacy, eTerSpec terrain_special,
	const cSpecial& spec, bool in_boat, bool boat_over) {
	if(!blocked)
		return true;
	if(terrain_special == eTerSpec::CHANGE_WHEN_STEP_ON || terrain_special == eTerSpec::CALL_SPECIAL)
		return true;
	// Prevent Action 'allow even if blocked/force allow' case:
	if(spec.type == eSpecType::CANT_ENTER && spec.ex2a > 0)
		return true;
	if(!is_legacy && in_boat && boat_over)
		return true;
	// Exile secret passages are found by walking into a wall.
	return !is_legacy;
}

#endif
