//
//  spell.cpp
//  BoE
//
//  Created by Celtic Minstrel on 14-12-12.
//
//

#include "spell.hpp"

#include "gamedef/ruleset.hpp"

#include "utility.hpp"

std::map<eSpell,cSpell> cSpell::dictionary;

cSpell::cSpell(eSpell id) : num(id), refer(REFER_YES), cost(0), range(0), level(0), need_select(SELECT_NO), type(eSkill::INVALID), when_cast(0) {
	
}

cSpell& cSpell::withRefer(eSpellRefer r) {
	refer = r;
	return *this;
}

cSpell& cSpell::withCost(int c) {
	cost = c;
	return *this;
}

cSpell& cSpell::withRange(int r) {
	range = r;
	return *this;
}

cSpell& cSpell::withTargetLock() {
	target_lock = true;
	return *this;
}

cSpell& cSpell::asLevel(int lvl) {
	level = lvl;
	return *this;
}

cSpell& cSpell::asType(eSkill t) {
	type = t;
	return *this;
}

cSpell& cSpell::needsSelect(eSpellSelect sel) {
	need_select = sel;
	peaceful = true;
	return *this;
}

cSpell& cSpell::asPeaceful() {
	peaceful = true;
	return *this;
}

cSpell& cSpell::when(eSpellWhen when) {
	when_cast |= when;
	return *this;
}

const cSpell& cSpell::finish() {
	dictionary.emplace(num, *this);
	return *this;
}

std::string cSpell::name() const {
	if(num == eSpell::NONE) return "INVALID SPELL";
	if(!name_override.empty()) return name_override;
	// Fallback for rulesets that don't name a spell: the shared string table.
	return get_str("magic-names", int(num) + 1);
}

bool cSpell::is_priest() const {
	// This is used to determine where the spell is implemented, not which skill is required.
	return int(num) >= 100;
}

void cSpell::ensure_table() {
	// The table is built from data; load the base ruleset the first time it is
	// needed. This never runs during static initialisation (nothing dereferences
	// a spell there), so the file read is safe.
	if(dictionary.empty()) rebuild(builtin_ruleset());
}

void cSpell::rebuild(const cRuleset& ruleset) {
	std::map<eSpell,cSpell> table;
	for(const RulesetSpell& rs : ruleset.spells()) {
		cSpell spell(rs.effect);
		spell.name_override = rs.name;
		spell.refer = rs.refer;
		spell.cost = rs.cost;
		spell.range = rs.range;
		spell.level = rs.level;
		spell.need_select = rs.need_select;
		spell.type = rs.type;
		spell.when_cast = rs.when_cast;
		spell.peaceful = rs.peaceful;
		spell.target_lock = rs.target_lock;
		// A slot may be addressed by its own id (BoE) while running another
		// game's effect; saves store the slot id, so key by it.
		// cSpell has no default constructor, so insert rather than operator[].
		table.insert_or_assign(eSpell(rs.id), spell);
	}
	dictionary = std::move(table);
}

const cSpell& operator*(eSpell spell_num) {
	cSpell::ensure_table();
	return cSpell::dictionary.at(spell_num);
}

int cSpell::mage_slots() {
	return static_cast<int>(current_ruleset().mage_slots);
}

int cSpell::priest_slots() {
	return static_cast<int>(current_ruleset().priest_slots);
}

eSpell cSpell::fromNum(eSkill type, int num) {
	int slots = type == eSkill::PRIEST_SPELLS ? priest_slots() : mage_slots();
	if(num < 0 || num >= slots) return eSpell::NONE;
	if(type == eSkill::MAGE_SPELLS)
		return eSpell(num);
	else if(type == eSkill::PRIEST_SPELLS)
		return eSpell(num + 100);
	return eSpell::NONE;
}

eSpell cSpell::fromNum(int num) {
	cSpell::ensure_table();
	eSpell check = eSpell(num);
	if(dictionary.find(check) == dictionary.end())
		return eSpell::NONE;
	return check;
}

// Spell definitions live in the ruleset data now (games/<game>/ruleset.xml,
// section <spells>). The runtime table below is filled from it; see
// cSpell::rebuild() and gamedef/ruleset.cpp.
