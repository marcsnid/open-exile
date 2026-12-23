//
//  monster_abilities.cpp
//  BoE
//
//  The monster ability catalogue: the engine keeps the behaviour, the ruleset
//  says which abilities exist, what they are called, and how the editor groups
//  them.
//

#include "scenario/monster_abilities.hpp"

#include <map>

#include "gamedef/ruleset.hpp"
#include "utility.hpp"

eMonstAbilCat builtin_monst_ability_category(eMonstAbil what) {
	if(what == eMonstAbil::NO_ABIL) return eMonstAbilCat::SPECIAL;
	if(what == eMonstAbil::MISSILE) return eMonstAbilCat::MISSILE;
	if(what >= eMonstAbil::DAMAGE && what <= eMonstAbil::STATUS2) return eMonstAbilCat::GENERAL;
	if(what >= eMonstAbil::SPLITS && what <= eMonstAbil::DEATH_TRIGGER) return eMonstAbilCat::SPECIAL;
	if(what == eMonstAbil::RADIATE) return eMonstAbilCat::RADIATE;
	if(what == eMonstAbil::SUMMON) return eMonstAbilCat::SUMMON;
	return eMonstAbilCat::INVALID;
}

namespace {
// id -> ruleset entry; rebuilt whenever the active ruleset changes.
std::map<int, const RulesetMonsterAbility*>& ability_index() {
	static std::map<int, const RulesetMonsterAbility*> index;
	return index;
}
} // namespace

void rebuild_monster_abilities(const cRuleset& ruleset) {
	auto& index = ability_index();
	index.clear();
	for(const RulesetMonsterAbility& abil : ruleset.monster_abilities()) index[abil.id] = &abil;
}

eMonstAbilCat getMonstAbilCategory(eMonstAbil what) {
	auto& index = ability_index();
	auto iter = index.find(static_cast<int>(what));
	if(iter != index.end()) return iter->second->category;
	return builtin_monst_ability_category(what);
}

std::string monster_ability_name(eMonstAbil abil) {
	auto& index = ability_index();
	auto iter = index.find(static_cast<int>(abil));
	if(iter != index.end() && !iter->second->name.empty()) return iter->second->name;
	// The shared string table stores these at position id + 79.
	return get_str("monster-abilities", 79 + static_cast<int>(abil));
}
