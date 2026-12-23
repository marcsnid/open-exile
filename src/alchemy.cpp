//
//  alchemy.cpp
//  BoE
//
//  Created by Celtic Minstrel on 2023-08-28.
//
//

#include "alchemy.hpp"

#include "gamedef/ruleset.hpp"

std::map<eAlchemy,cAlchemy> cAlchemy::dictionary;

// Fail chance lookup, based on adjusted skill
const std::array<short, 9> cAlchemy::fail_chances = {
	50,40,30,20,10,
	8,6,4,2,
};

cAlchemy::cAlchemy(eAlchemy id) : id(id) {}

cAlchemy& cAlchemy::withValue(short val) {
	value = val;
	return *this;
}

cAlchemy& cAlchemy::withDifficulty(int d) {
	difficulty = d;
	return *this;
}

cAlchemy& cAlchemy::withIngredient(eItemAbil ingred) {
	ingred1 = ingred;
	ingred2 = eItemAbil::NONE;
	return *this;
}

cAlchemy& cAlchemy::withIngredients(eItemAbil first, eItemAbil second) {
	ingred1 = first;
	ingred2 = second;
	return *this;
}

cAlchemy& cAlchemy::withAbility(eItemAbil abil, int stren) {
	ability = abil;
	abil_strength = stren;
	return *this;
}

cAlchemy& cAlchemy::withAbility(eItemAbil abil, int stren, eStatus status) {
	withAbility(abil, stren);
	abil_data.status = status;
	return *this;
}

cAlchemy& cAlchemy::withUse(eItemUse use) {
	magic_use_type = use;
	return *this;
}

const cAlchemy& cAlchemy::finish() {
	dictionary.emplace(id, *this);
	return *this;
}

short cAlchemy::fail_chance(short skill) const {
	if(skill < difficulty) return 100;
	if(skill - difficulty > fail_chances.size()) return 0;
	return fail_chances[skill - difficulty];
}

short cAlchemy::charges(short skill) const {
	if(skill < difficulty) return 0;
	short diff = skill - difficulty;
	if(diff >= 11) return 3;
	if(diff >= 5) return 2;
	return 1;
}

bool cAlchemy::can_make(short skill) const {
	return fail_chance(skill) < 100;
}

void cAlchemy::ensure_table() {
	if(dictionary.empty()) rebuild(builtin_ruleset());
}

const std::map<eAlchemy,cAlchemy>& cAlchemy::all_recipes() {
	ensure_table();
	return dictionary;
}

void cAlchemy::rebuild(const cRuleset& ruleset) {
	std::map<eAlchemy,cAlchemy> table;
	for(const RulesetAlchemy& rs : ruleset.alchemy()) {
		cAlchemy recipe(eAlchemy(rs.id));
		recipe.value = rs.value;
		recipe.difficulty = rs.difficulty;
		recipe.ability = rs.ability;
		recipe.abil_strength = rs.abil_strength;
		recipe.abil_data.value = rs.abil_data;
		recipe.ingred1 = rs.ingred1;
		recipe.ingred2 = rs.ingred2;
		recipe.magic_use_type = rs.use;
		table.insert_or_assign(eAlchemy(rs.id), recipe);
	}
	dictionary = std::move(table);
}

const cAlchemy& operator* (eAlchemy alch) {
	cAlchemy::ensure_table();
	return cAlchemy::dictionary.at(alch);
}

// Recipes live in the ruleset data now (games/<game>/ruleset.xml, section
// <alchemy>); cAlchemy::rebuild() fills the table from it.
