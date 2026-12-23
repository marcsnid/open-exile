//
//  rules_text.cpp
//  BoE
//

#include "scenario/rules_text.hpp"

#include <map>

#include "gamedef/ruleset.hpp"
#include "utility.hpp"

namespace {
std::map<int, const RulesetSkill*>& skill_index() {
	static std::map<int, const RulesetSkill*> index;
	return index;
}
std::map<int, const RulesetTextEntry*>& trait_index() {
	static std::map<int, const RulesetTextEntry*> index;
	return index;
}
std::map<int, const RulesetTextEntry*>& race_index() {
	static std::map<int, const RulesetTextEntry*> index;
	return index;
}

std::string lookup(const std::map<int, const RulesetTextEntry*>& index, int id, bool description,
		const char* list, int fallback_position) {
	auto iter = index.find(id);
	if(iter != index.end()) {
		const std::string& text = description ? iter->second->description : iter->second->name;
		if(!text.empty()) return text;
	}
	if(fallback_position <= 0) return "";
	return get_str(list, fallback_position);
}

// The shared string table's layout, kept as the fallback for entries a ruleset
// does not name.
int skill_position(eSkill skill, bool description) {
	int id = static_cast<int>(skill);
	if(id < 0 || id > 18) return 0;
	return id * 2 + (description ? 2 : 1);
}
int trait_position(eTrait trait, bool description) {
	int id = static_cast<int>(trait);
	int base;
	if(id >= 0 && id <= 9) base = id * 2 + 1;
	// The old code used 22 + 2(n-10) for the *description* (it fed the help
	// panel); the name is one line earlier.
	else if(id >= 10 && id <= 16) base = 21 + (id - 10) * 2;
	else return 0;
	return base + (description ? 1 : 0);
}
int race_position(eRace race, bool description) {
	int id = static_cast<int>(race);
	if(id < 0) return 0;
	return 35 + id * 2 + (description ? 1 : 0);
}
} // namespace

void rebuild_rule_text(const cRuleset& ruleset) {
	auto fill = [](std::map<int, const RulesetTextEntry*>& index, const std::vector<RulesetTextEntry>& entries) {
		index.clear();
		for(const RulesetTextEntry& entry : entries) index[entry.id] = &entry;
	};
	skill_index().clear();
	for(const RulesetSkill& skill : ruleset.skills()) skill_index()[skill.id] = &skill;
	fill(trait_index(), ruleset.traits());
	fill(race_index(), ruleset.races());
}

namespace {
std::string skill_text(eSkill skill, bool description) {
	auto& index = skill_index();
	auto iter = index.find(static_cast<int>(skill));
	if(iter != index.end()) {
		const std::string& text = description ? iter->second->description : iter->second->name;
		if(!text.empty()) return text;
	}
	int position = skill_position(skill, description);
	if(position <= 0) return "";
	return get_str("skills", position);
}
} // namespace

std::string skill_name(eSkill skill) {
	return skill_text(skill, false);
}
std::string skill_description(eSkill skill) {
	return skill_text(skill, true);
}
std::string trait_name(eTrait trait) {
	return lookup(trait_index(), static_cast<int>(trait), false, "traits", trait_position(trait, false));
}
std::string trait_description(eTrait trait) {
	return lookup(trait_index(), static_cast<int>(trait), true, "traits", trait_position(trait, true));
}
std::string race_name(eRace race) {
	return lookup(race_index(), static_cast<int>(race), false, "traits", race_position(race, false));
}
std::string race_description(eRace race) {
	return lookup(race_index(), static_cast<int>(race), true, "traits", race_position(race, true));
}

int builtin_race_xp_modifier(eRace race) {
	switch(race) {
		case eRace::NEPHIL: return 12;
		case eRace::SLITH: return 20;
		case eRace::VAHNATAI: return 18;
		default: return 0;
	}
}

int builtin_trait_xp_modifier(eTrait trait) {
	switch(trait) {
		case eTrait::TOUGHNESS: return 10;
		case eTrait::MAGICALLY_APT: return 20;
		case eTrait::AMBIDEXTROUS: return 8;
		case eTrait::NIMBLE: return 10;
		case eTrait::CAVE_LORE: return 4;
		case eTrait::WOODSMAN: return 6;
		case eTrait::GOOD_CONST: return 10;
		case eTrait::HIGHLY_ALERT: return 7;
		case eTrait::STRENGTH: return 12;
		case eTrait::RECUPERATION: return 15;
		case eTrait::SLUGGISH: return -10;
		case eTrait::MAGICALLY_INEPT: return -8;
		case eTrait::FRAIL: return -8;
		case eTrait::CHRONIC_DISEASE: return -20;
		case eTrait::BAD_BACK: return -8;
		case eTrait::PACIFIST: return -40;
		case eTrait::ANAMA: return -10;
		default: return 0;
	}
}

int race_xp_modifier(eRace race) {
	auto& index = race_index();
	auto iter = index.find(static_cast<int>(race));
	if(iter != index.end()) return iter->second->xp_modifier;
	return builtin_race_xp_modifier(race);
}

int trait_xp_modifier(eTrait trait) {
	auto& index = trait_index();
	auto iter = index.find(static_cast<int>(trait));
	if(iter != index.end()) return iter->second->xp_modifier;
	return builtin_trait_xp_modifier(trait);
}
