//
//  rules_text.hpp
//  BoE
//
//  Display text for skills, traits and races. These used to be read straight out
//  of one shifted string table (skills.txt name at 2n+1, description at 2n+2;
//  good traits at 2n+1, bad traits at 22+2(n-10), races at 35+2r). The ruleset now
//  says it explicitly, so a game can rename any of it.
//

#ifndef BOE_SCENARIO_RULES_TEXT_HPP
#define BOE_SCENARIO_RULES_TEXT_HPP

#include <string>

#include "race.hpp"
#include "skills_traits.hpp"

/// Rebuild the skill/trait/race text tables from a ruleset.
void rebuild_rule_text(const class cRuleset& ruleset);

std::string skill_name(eSkill skill);
std::string skill_description(eSkill skill);
std::string trait_name(eTrait trait);
std::string trait_description(eTrait trait);
std::string race_name(eRace race);
std::string race_description(eRace race);

/// Experience-per-level modifiers (BoE: races 0/12/20/18…, traits ±10 etc).
/// The engine's built-ins are the fallback and the oracle for the ruleset data.
int builtin_race_xp_modifier(eRace race);
int builtin_trait_xp_modifier(eTrait trait);
int race_xp_modifier(eRace race);
int trait_xp_modifier(eTrait trait);

#endif
