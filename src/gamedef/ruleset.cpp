//
//  ruleset.cpp
//  BoE
//

#include "gamedef/ruleset.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

#include "fileio/resmgr/res_strings.hpp"
#include "scenario/rules_text.hpp"
#include "scenario/shop.hpp"
#include "tools/stringutil.hpp"

namespace {

// Enum <-> name. The names are what the data files use; keeping them explicit
// means a typo in a ruleset is a load error instead of a silently wrong ruleset.
template<typename Enum>
struct enum_names {
	const char* const* names;
	size_t count;
	std::string to_name(Enum value) const {
		auto i = static_cast<size_t>(value);
		if(i >= count) throw std::invalid_argument("enum value out of range");
		return names[i];
	}
	bool from_name(const std::string& name, Enum& out) const {
		for(size_t i = 0; i < count; i++) {
			if(name == names[i]) {
				out = static_cast<Enum>(i);
				return true;
			}
		}
		return false;
	}
};

// eSkill has INVALID = -1, so it needs its own mapping rather than the generic
// index-based one below.
const char* const skill_names[] = {"STRENGTH", "DEXTERITY", "INTELLIGENCE", "EDGED_WEAPONS",
	"BASHING_WEAPONS", "POLE_WEAPONS", "THROWN_MISSILES", "ARCHERY", "DEFENSE", "MAGE_SPELLS",
	"PRIEST_SPELLS", "MAGE_LORE", "ALCHEMY", "ITEM_LORE", "DISARM_TRAPS", "LOCKPICKING",
	"ASSASSINATION", "POISON", "LUCK", "MAX_HP", "MAX_SP"};

std::string skill_token(eSkill skill) {
	if(skill == eSkill::INVALID) return "INVALID";
	auto i = static_cast<size_t>(skill);
	if(i >= std::size(skill_names)) throw std::invalid_argument("skill out of range");
	return skill_names[i];
}

bool skill_from_token(const std::string& name, eSkill& out) {
	if(name == "INVALID") {
		out = eSkill::INVALID;
		return true;
	}
	for(size_t i = 0; i < std::size(skill_names); i++) {
		if(name == skill_names[i]) {
			out = static_cast<eSkill>(i);
			return true;
		}
	}
	return false;
}
const char* const refer_names[] = {"YES", "IMMED", "TARGET", "FANCY"};
const char* const select_names[] = {"NO", "ACTIVE", "ANY", "DEAD", "STONE"};

const char* const when_names[] = {"combat", "town", "outdoors"};
const char* const item_cat_names[] = {"MISC", "MISSILE_WEAPON", "MISSILE_AMMO", "HANDS"};
const char* const abil_cat_names[] = {"INVALID", "WEAPON", "GENERAL", "USABLE", "REAGENT"};
const char* const monst_abil_cat_names[] = {"INVALID", "MISSILE", "GENERAL", "SUMMON", "RADIATE", "SPECIAL"};

std::string monst_abil_cat_name(eMonstAbilCat cat) {
	auto i = static_cast<size_t>(cat);
	if(i >= std::size(monst_abil_cat_names)) throw std::invalid_argument("monster ability category out of range");
	return monst_abil_cat_names[i];
}

bool monst_abil_cat_from_name(const std::string& name, eMonstAbilCat& out) {
	for(size_t i = 0; i < std::size(monst_abil_cat_names); i++) {
		if(name == monst_abil_cat_names[i]) {
			out = static_cast<eMonstAbilCat>(i);
			return true;
		}
	}
	return false;
}

std::string abil_cat_name(eItemAbilCat cat) {
	int i = static_cast<int>(cat) + 1;  // eItemAbilCat has INVALID = -1
	if(i < 0 || size_t(i) >= std::size(abil_cat_names)) throw std::invalid_argument("item ability category out of range");
	return abil_cat_names[i];
}

bool abil_cat_from_name(const std::string& name, eItemAbilCat& out) {
	for(size_t i = 0; i < std::size(abil_cat_names); i++) {
		if(name == abil_cat_names[i]) {
			out = static_cast<eItemAbilCat>(int(i) - 1);
			return true;
		}
	}
	return false;
}

std::string item_cat_name(eItemCat cat) {
	auto i = static_cast<size_t>(cat);
	if(i >= std::size(item_cat_names)) throw std::invalid_argument("item category out of range");
	return item_cat_names[i];
}

bool item_cat_from_name(const std::string& name, eItemCat& out) {
	for(size_t i = 0; i < std::size(item_cat_names); i++) {
		if(name == item_cat_names[i]) {
			out = static_cast<eItemCat>(i);
			return true;
		}
	}
	return false;
}

enum_names<eSpellRefer> refers{refer_names, std::size(refer_names)};
enum_names<eSpellSelect> selects{select_names, std::size(select_names)};

std::string spell_action_name(eSpell spell) {
	return util::lexical_cast<std::string>(static_cast<int>(spell));
}

} // namespace

bool RulesetSkill::operator==(const RulesetSkill& other) const {
	return id == other.id && name == other.name && description == other.description
		&& cost == other.cost && gold_cost == other.gold_cost && max_level == other.max_level;
}

bool RulesetAlchemy::operator==(const RulesetAlchemy& other) const {
	return id == other.id && value == other.value && difficulty == other.difficulty
		&& ability == other.ability && abil_strength == other.abil_strength
		&& abil_data == other.abil_data && ingred1 == other.ingred1
		&& ingred2 == other.ingred2 && use == other.use;
}

bool RulesetTextEntry::operator==(const RulesetTextEntry& other) const {
	return id == other.id && name == other.name && description == other.description
		&& xp_modifier == other.xp_modifier;
}

bool RulesetMonsterAbility::operator==(const RulesetMonsterAbility& other) const {
	return id == other.id && name == other.name && category == other.category;
}

bool RulesetItemAbility::operator==(const RulesetItemAbility& other) const {
	return id == other.id && name == other.name && category == other.category;
}

bool RulesetItemType::operator==(const RulesetItemType& other) const {
	return id == other.id && name == other.name && display_name == other.display_name
		&& exclusion == other.exclusion && equip_count == other.equip_count
		&& num_hands == other.num_hands && is_armour == other.is_armour
		&& is_weapon == other.is_weapon && is_missile == other.is_missile;
}

bool RulesetSpell::operator==(const RulesetSpell& other) const {
	return id == other.id && effect == other.effect && name == other.name && type == other.type
		&& cost == other.cost && range == other.range && level == other.level
		&& refer == other.refer && need_select == other.need_select
		&& when_cast == other.when_cast && peaceful == other.peaceful
		&& target_lock == other.target_lock;
}

void cRuleset::reindex() {
	std::stable_sort(spells_.begin(), spells_.end(), [](const RulesetSpell& a, const RulesetSpell& b) {
		return a.id < b.id;
	});
	spells_.erase(std::unique(spells_.begin(), spells_.end(), [](const RulesetSpell& a, const RulesetSpell& b) {
		return a.id == b.id;
	}), spells_.end());
}

void cRuleset::set_item_types(std::vector<RulesetItemType> types) {
	item_types_ = std::move(types);
	std::stable_sort(item_types_.begin(), item_types_.end(),
		[](const RulesetItemType& a, const RulesetItemType& b) { return a.id < b.id; });
	item_types_.erase(std::unique(item_types_.begin(), item_types_.end(),
		[](const RulesetItemType& a, const RulesetItemType& b) { return a.id == b.id; }), item_types_.end());
}

const RulesetItemType* cRuleset::find_item_type(int id) const {
	auto iter = std::lower_bound(item_types_.begin(), item_types_.end(), id,
		[](const RulesetItemType& type, int value) { return type.id < value; });
	if(iter == item_types_.end() || iter->id != id) return nullptr;
	return &*iter;
}

namespace {
void sort_text_entries(std::vector<RulesetTextEntry>& entries) {
	std::stable_sort(entries.begin(), entries.end(),
		[](const RulesetTextEntry& a, const RulesetTextEntry& b) { return a.id < b.id; });
	entries.erase(std::unique(entries.begin(), entries.end(),
		[](const RulesetTextEntry& a, const RulesetTextEntry& b) { return a.id == b.id; }), entries.end());
}

const RulesetTextEntry* find_text_entry(const std::vector<RulesetTextEntry>& entries, int id) {
	auto iter = std::lower_bound(entries.begin(), entries.end(), id,
		[](const RulesetTextEntry& entry, int value) { return entry.id < value; });
	if(iter == entries.end() || iter->id != id) return nullptr;
	return &*iter;
}
} // namespace

void cRuleset::set_alchemy(std::vector<RulesetAlchemy> recipes) {
	alchemy_ = std::move(recipes);
	std::stable_sort(alchemy_.begin(), alchemy_.end(),
		[](const RulesetAlchemy& a, const RulesetAlchemy& b) { return a.id < b.id; });
	alchemy_.erase(std::unique(alchemy_.begin(), alchemy_.end(),
		[](const RulesetAlchemy& a, const RulesetAlchemy& b) { return a.id == b.id; }), alchemy_.end());
}

const RulesetAlchemy* cRuleset::find_alchemy(int id) const {
	auto iter = std::lower_bound(alchemy_.begin(), alchemy_.end(), id,
		[](const RulesetAlchemy& recipe, int value) { return recipe.id < value; });
	if(iter == alchemy_.end() || iter->id != id) return nullptr;
	return &*iter;
}

void cRuleset::set_terrain_abilities(std::vector<RulesetTerrainAbility> abilities) {
	terrain_abilities_ = std::move(abilities);
	std::stable_sort(terrain_abilities_.begin(), terrain_abilities_.end(),
		[](const RulesetTerrainAbility& a, const RulesetTerrainAbility& b) { return a.id < b.id; });
	terrain_abilities_.erase(std::unique(terrain_abilities_.begin(), terrain_abilities_.end(),
		[](const RulesetTerrainAbility& a, const RulesetTerrainAbility& b) { return a.id == b.id; }), terrain_abilities_.end());
}

const RulesetTerrainAbility* cRuleset::find_terrain_ability(int id) const {
	auto iter = std::lower_bound(terrain_abilities_.begin(), terrain_abilities_.end(), id,
		[](const RulesetTerrainAbility& abil, int value) { return abil.id < value; });
	if(iter == terrain_abilities_.end() || iter->id != id) return nullptr;
	return &*iter;
}

void cRuleset::set_skills(std::vector<RulesetSkill> entries) {
	skills_ = std::move(entries);
	std::stable_sort(skills_.begin(), skills_.end(),
		[](const RulesetSkill& a, const RulesetSkill& b) { return a.id < b.id; });
	skills_.erase(std::unique(skills_.begin(), skills_.end(),
		[](const RulesetSkill& a, const RulesetSkill& b) { return a.id == b.id; }), skills_.end());
}
void cRuleset::set_traits(std::vector<RulesetTextEntry> entries) {
	traits_ = std::move(entries);
	sort_text_entries(traits_);
}
void cRuleset::set_races(std::vector<RulesetTextEntry> entries) {
	races_ = std::move(entries);
	sort_text_entries(races_);
}
const RulesetSkill* cRuleset::find_skill(int id) const {
	auto iter = std::lower_bound(skills_.begin(), skills_.end(), id,
		[](const RulesetSkill& skill, int value) { return skill.id < value; });
	if(iter == skills_.end() || iter->id != id) return nullptr;
	return &*iter;
}
const RulesetTextEntry* cRuleset::find_trait(int id) const { return find_text_entry(traits_, id); }
const RulesetTextEntry* cRuleset::find_race(int id) const { return find_text_entry(races_, id); }

void cRuleset::set_monster_abilities(std::vector<RulesetMonsterAbility> abilities) {
	monster_abilities_ = std::move(abilities);
	std::stable_sort(monster_abilities_.begin(), monster_abilities_.end(),
		[](const RulesetMonsterAbility& a, const RulesetMonsterAbility& b) { return a.id < b.id; });
	monster_abilities_.erase(std::unique(monster_abilities_.begin(), monster_abilities_.end(),
		[](const RulesetMonsterAbility& a, const RulesetMonsterAbility& b) { return a.id == b.id; }), monster_abilities_.end());
}

const RulesetMonsterAbility* cRuleset::find_monster_ability(int id) const {
	auto iter = std::lower_bound(monster_abilities_.begin(), monster_abilities_.end(), id,
		[](const RulesetMonsterAbility& abil, int value) { return abil.id < value; });
	if(iter == monster_abilities_.end() || iter->id != id) return nullptr;
	return &*iter;
}

void cRuleset::set_item_abilities(std::vector<RulesetItemAbility> abilities) {
	item_abilities_ = std::move(abilities);
	std::stable_sort(item_abilities_.begin(), item_abilities_.end(),
		[](const RulesetItemAbility& a, const RulesetItemAbility& b) { return a.id < b.id; });
	item_abilities_.erase(std::unique(item_abilities_.begin(), item_abilities_.end(),
		[](const RulesetItemAbility& a, const RulesetItemAbility& b) { return a.id == b.id; }), item_abilities_.end());
}

const RulesetItemAbility* cRuleset::find_item_ability(int id) const {
	auto iter = std::lower_bound(item_abilities_.begin(), item_abilities_.end(), id,
		[](const RulesetItemAbility& abil, int value) { return abil.id < value; });
	if(iter == item_abilities_.end() || iter->id != id) return nullptr;
	return &*iter;
}

void cRuleset::set_spells(std::vector<RulesetSpell> spells) {
	spells_ = std::move(spells);
	reindex();
}

const RulesetSpell* cRuleset::find_spell(int id) const {
	auto iter = std::lower_bound(spells_.begin(), spells_.end(), id,
		[](const RulesetSpell& spell, int value) { return spell.id < value; });
	if(iter == spells_.end() || iter->id != id) return nullptr;
	return &*iter;
}

int cRuleset::spell_slot(eSpell spell) const {
	int id = static_cast<int>(spell);
	if(id < 0) return -1;
	auto iter = std::lower_bound(spells_.begin(), spells_.end(), id,
		[](const RulesetSpell& rs, int value) { return rs.id < value; });
	if(iter == spells_.end() || iter->id != id) return -1;
	return static_cast<int>(iter - spells_.begin());
}

void cRuleset::merge(const cRuleset& over) {
	game = over.game;
	max_party = over.max_party;
	start_skill_points = over.start_skill_points;
	start_skill_level = over.start_skill_level;
	start_hp = over.start_hp;
	start_sp = over.start_sp;
	start_exp_adj = over.start_exp_adj;
	prefab_skill_points = over.prefab_skill_points;
	prefab_hp = over.prefab_hp;
	prefab_sp = over.prefab_sp;
	prefab_exp_adj = over.prefab_exp_adj;
	default_party = over.default_party;
	xp_base = over.xp_base;
	mage_slots = over.mage_slots;
	priest_slots = over.priest_slots;
	icon_sheet = over.icon_sheet;
	for(const RulesetTerrainAbility& abil : over.terrain_abilities_) {
		auto iter = std::lower_bound(terrain_abilities_.begin(), terrain_abilities_.end(), abil.id,
			[](const RulesetTerrainAbility& ra, int value) { return ra.id < value; });
		if(iter != terrain_abilities_.end() && iter->id == abil.id) *iter = abil;
		else terrain_abilities_.insert(iter, abil);
	}
	if(!over.skill_bonus_.empty()) skill_bonus_ = over.skill_bonus_;
	if(!over.shop_cost_mult_.empty()) shop_cost_mult_ = over.shop_cost_mult_;
	for(const RulesetAlchemy& recipe : over.alchemy_) {
		auto iter = std::lower_bound(alchemy_.begin(), alchemy_.end(), recipe.id,
			[](const RulesetAlchemy& ra, int value) { return ra.id < value; });
		if(iter != alchemy_.end() && iter->id == recipe.id) *iter = recipe;
		else alchemy_.insert(iter, recipe);
	}
	auto merge_text = [](std::vector<RulesetTextEntry>& into, const std::vector<RulesetTextEntry>& from) {
		for(const RulesetTextEntry& entry : from) {
			auto iter = std::lower_bound(into.begin(), into.end(), entry.id,
				[](const RulesetTextEntry& e, int value) { return e.id < value; });
			if(iter != into.end() && iter->id == entry.id) *iter = entry;
			else into.insert(iter, entry);
		}
	};
	for(const RulesetSkill& skill : over.skills_) {
		auto iter = std::lower_bound(skills_.begin(), skills_.end(), skill.id,
			[](const RulesetSkill& e, int value) { return e.id < value; });
		if(iter != skills_.end() && iter->id == skill.id) *iter = skill;
		else skills_.insert(iter, skill);
	}
	merge_text(traits_, over.traits_);
	merge_text(races_, over.races_);
	for(const RulesetMonsterAbility& abil : over.monster_abilities_) {
		auto iter = std::lower_bound(monster_abilities_.begin(), monster_abilities_.end(), abil.id,
			[](const RulesetMonsterAbility& ra, int value) { return ra.id < value; });
		if(iter != monster_abilities_.end() && iter->id == abil.id) *iter = abil;
		else monster_abilities_.insert(iter, abil);
	}
	for(const RulesetItemAbility& abil : over.item_abilities_) {
		auto iter = std::lower_bound(item_abilities_.begin(), item_abilities_.end(), abil.id,
			[](const RulesetItemAbility& ra, int value) { return ra.id < value; });
		if(iter != item_abilities_.end() && iter->id == abil.id) *iter = abil;
		else item_abilities_.insert(iter, abil);
	}
	for(const RulesetItemType& type : over.item_types_) {
		auto iter = std::lower_bound(item_types_.begin(), item_types_.end(), type.id,
			[](const RulesetItemType& rt, int value) { return rt.id < value; });
		if(iter != item_types_.end() && iter->id == type.id) *iter = type;
		else item_types_.insert(iter, type);
	}
	for(const RulesetSpell& spell : over.spells_) {
		auto iter = std::lower_bound(spells_.begin(), spells_.end(), spell.id,
			[](const RulesetSpell& rs, int value) { return rs.id < value; });
		if(iter != spells_.end() && iter->id == spell.id) *iter = spell;
		else spells_.insert(iter, spell);
	}
	reindex();
}

bool cRuleset::operator==(const cRuleset& other) const {
	if(game != other.game || max_party != other.max_party || default_party != other.default_party
		|| mage_slots != other.mage_slots || priest_slots != other.priest_slots
		|| xp_base != other.xp_base || icon_sheet != other.icon_sheet
		|| start_skill_points != other.start_skill_points || start_skill_level != other.start_skill_level
		|| start_hp != other.start_hp || start_sp != other.start_sp || start_exp_adj != other.start_exp_adj
		|| prefab_skill_points != other.prefab_skill_points || prefab_hp != other.prefab_hp
		|| prefab_sp != other.prefab_sp || prefab_exp_adj != other.prefab_exp_adj) return false;
	if(spells_.size() != other.spells_.size()) return false;
	if(item_types_.size() != other.item_types_.size()) return false;
	if(item_abilities_.size() != other.item_abilities_.size()) return false;
	if(monster_abilities_.size() != other.monster_abilities_.size()) return false;
	if(skills_.size() != other.skills_.size()) return false;
	if(traits_.size() != other.traits_.size()) return false;
	if(races_.size() != other.races_.size()) return false;
	if(alchemy_.size() != other.alchemy_.size()) return false;
	if(skill_bonus_ != other.skill_bonus_ || shop_cost_mult_ != other.shop_cost_mult_) return false;
	if(terrain_abilities_.size() != other.terrain_abilities_.size()) return false;
	if(!std::equal(terrain_abilities_.begin(), terrain_abilities_.end(), other.terrain_abilities_.begin())) return false;
	return std::equal(spells_.begin(), spells_.end(), other.spells_.begin())
		&& std::equal(item_types_.begin(), item_types_.end(), other.item_types_.begin())
		&& std::equal(item_abilities_.begin(), item_abilities_.end(), other.item_abilities_.begin())
		&& std::equal(monster_abilities_.begin(), monster_abilities_.end(), other.monster_abilities_.begin())
		&& std::equal(skills_.begin(), skills_.end(), other.skills_.begin())
		&& std::equal(traits_.begin(), traits_.end(), other.traits_.begin())
		&& std::equal(races_.begin(), races_.end(), other.races_.begin())
		&& std::equal(alchemy_.begin(), alchemy_.end(), other.alchemy_.begin());
}

void cRuleset::parse_element(const xml::Element& elem) {
	using namespace xml;
	if(elem.HasAttribute("game")) game = elem.GetAttribute("game");
	// Every attribute is optional: a ruleset only declares what it changes.
	if(elem.HasAttribute("max-party")) max_party = util::lexical_cast<unsigned>(elem.GetAttribute("max-party"));
	if(elem.HasAttribute("default-party")) default_party = util::lexical_cast<unsigned>(elem.GetAttribute("default-party"));
	if(elem.HasAttribute("mage-slots")) mage_slots = util::lexical_cast<unsigned>(elem.GetAttribute("mage-slots"));
	if(elem.HasAttribute("priest-slots")) priest_slots = util::lexical_cast<unsigned>(elem.GetAttribute("priest-slots"));
	if(elem.HasAttribute("xp-base")) xp_base = util::lexical_cast<int>(elem.GetAttribute("xp-base"));
	if(elem.HasAttribute("monster-sight")) monster_sight = util::lexical_cast<int>(elem.GetAttribute("monster-sight"));
	// <character start-skill-points="65" start-hp="6" ... prefab-skill-points="60" .../>
	if(xml::Element* ch = elem.FirstChildElement("character", false)) {
		if(ch->HasAttribute("start-skill-points")) start_skill_points = util::lexical_cast<int>(ch->GetAttribute("start-skill-points"));
		if(ch->HasAttribute("start-skill-level")) start_skill_level = util::lexical_cast<int>(ch->GetAttribute("start-skill-level"));
		if(ch->HasAttribute("start-hp")) start_hp = util::lexical_cast<int>(ch->GetAttribute("start-hp"));
		if(ch->HasAttribute("start-sp")) start_sp = util::lexical_cast<int>(ch->GetAttribute("start-sp"));
		if(ch->HasAttribute("start-exp-adj")) start_exp_adj = util::lexical_cast<int>(ch->GetAttribute("start-exp-adj"));
		if(ch->HasAttribute("prefab-skill-points")) prefab_skill_points = util::lexical_cast<int>(ch->GetAttribute("prefab-skill-points"));
		if(ch->HasAttribute("prefab-hp")) prefab_hp = util::lexical_cast<int>(ch->GetAttribute("prefab-hp"));
		if(ch->HasAttribute("prefab-sp")) prefab_sp = util::lexical_cast<int>(ch->GetAttribute("prefab-sp"));
		if(ch->HasAttribute("prefab-exp-adj")) prefab_exp_adj = util::lexical_cast<int>(ch->GetAttribute("prefab-exp-adj"));
	}
	if(elem.HasAttribute("icon-sheet")) icon_sheet = elem.GetAttribute("icon-sheet");
	read_from(elem);
}

void cRuleset::read_from(const xml::Element& elem) {
	if(xml::Element* ter_elem = elem.FirstChildElement("terrain-abilities", false)) {
		std::vector<RulesetTerrainAbility> abilities = terrain_abilities_;
		for(xml::Element* iter = ter_elem->FirstChildElement("terrain-ability", false); iter; iter = iter->NextSiblingElement("terrain-ability", false)) {
			RulesetTerrainAbility abil;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset terrain-ability is missing an id");
			abil.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("edits-special")) abil.edits_special = iter->GetAttribute("edits-special") == "true";
			for(int slot = 0; slot < 3; slot++) {
				std::string prefix = "flag-" + std::to_string(slot + 1) + "-";
				RulesetTerrainFlag& flag = abil.flags[slot];
				if(iter->HasAttribute(prefix + "picker")) flag.picker = iter->GetAttribute(prefix + "picker");
				if(iter->HasAttribute(prefix + "min")) flag.min = util::lexical_cast<int>(iter->GetAttribute(prefix + "min"));
				if(iter->HasAttribute(prefix + "max")) flag.max = iter->GetAttribute(prefix + "max");
				if(iter->HasAttribute(prefix + "label")) flag.label = iter->GetAttribute(prefix + "label");
			}
			auto existing = std::find_if(abilities.begin(), abilities.end(), [&](const RulesetTerrainAbility& ra) { return ra.id == abil.id; });
			if(existing != abilities.end()) *existing = abil;
			else abilities.push_back(abil);
		}
		set_terrain_abilities(std::move(abilities));
	}

	if(xml::Element* level_elem = elem.FirstChildElement("level-tables", false)) {
		auto read_list = [](const std::string& text) {
			std::vector<short> values;
			std::stringstream in(text);
			std::string item;
			while(std::getline(in, item, ',')) {
				if(item.empty()) continue;
				values.push_back(static_cast<short>(util::lexical_cast<int>(item)));
			}
			return values;
		};
		if(level_elem->HasAttribute("skill-bonus")) skill_bonus_ = read_list(level_elem->GetAttribute("skill-bonus"));
		if(level_elem->HasAttribute("shop-cost-multiplier")) shop_cost_mult_ = read_list(level_elem->GetAttribute("shop-cost-multiplier"));
	}

	if(xml::Element* alch_elem = elem.FirstChildElement("alchemy", false)) {
		std::vector<RulesetAlchemy> recipes = alchemy_;
		for(xml::Element* iter = alch_elem->FirstChildElement("recipe", false); iter; iter = iter->NextSiblingElement("recipe", false)) {
			RulesetAlchemy recipe;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset recipe is missing an id");
			recipe.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("value")) recipe.value = util::lexical_cast<short>(iter->GetAttribute("value"));
			if(iter->HasAttribute("difficulty")) recipe.difficulty = util::lexical_cast<int>(iter->GetAttribute("difficulty"));
			if(iter->HasAttribute("ability")) recipe.ability = static_cast<eItemAbil>(util::lexical_cast<int>(iter->GetAttribute("ability")));
			if(iter->HasAttribute("ability-strength")) recipe.abil_strength = util::lexical_cast<unsigned>(iter->GetAttribute("ability-strength"));
			if(iter->HasAttribute("ability-data")) recipe.abil_data = util::lexical_cast<unsigned>(iter->GetAttribute("ability-data"));
			if(iter->HasAttribute("ingredient-1")) recipe.ingred1 = static_cast<eItemAbil>(util::lexical_cast<int>(iter->GetAttribute("ingredient-1")));
			if(iter->HasAttribute("ingredient-2")) recipe.ingred2 = static_cast<eItemAbil>(util::lexical_cast<int>(iter->GetAttribute("ingredient-2")));
			if(iter->HasAttribute("use")) recipe.use = static_cast<eItemUse>(util::lexical_cast<int>(iter->GetAttribute("use")));
			auto existing = std::find_if(recipes.begin(), recipes.end(), [&](const RulesetAlchemy& r) { return r.id == recipe.id; });
			if(existing != recipes.end()) *existing = recipe;
			else recipes.push_back(recipe);
		}
		set_alchemy(std::move(recipes));
	}

	// Skills, traits and races: <skills><skill id name description/></skills> etc.
	auto read_text = [&elem](const char* list_tag, const char* item_tag, std::vector<RulesetTextEntry>& into) {
		xml::Element* list = elem.FirstChildElement(list_tag, false);
		if(!list) return;
		std::vector<RulesetTextEntry> entries = into;
		for(xml::Element* iter = list->FirstChildElement(item_tag, false); iter; iter = iter->NextSiblingElement(item_tag, false)) {
			RulesetTextEntry entry;
			if(!iter->HasAttribute("id")) throw std::runtime_error(std::string("ruleset ") + item_tag + " is missing an id");
			entry.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("name")) entry.name = iter->GetAttribute("name");
			if(iter->HasAttribute("description")) entry.description = iter->GetAttribute("description");
			if(iter->HasAttribute("xp-modifier")) entry.xp_modifier = util::lexical_cast<int>(iter->GetAttribute("xp-modifier"));
			auto existing = std::find_if(entries.begin(), entries.end(), [&](const RulesetTextEntry& e) { return e.id == entry.id; });
			if(existing != entries.end()) *existing = entry;
			else entries.push_back(entry);
		}
		into = std::move(entries);
	};
	if(xml::Element* list = elem.FirstChildElement("skills", false)) {
		std::vector<RulesetSkill> entries = skills_;
		for(xml::Element* iter = list->FirstChildElement("skill", false); iter; iter = iter->NextSiblingElement("skill", false)) {
			RulesetSkill entry;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset skill is missing an id");
			entry.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("name")) entry.name = iter->GetAttribute("name");
			if(iter->HasAttribute("description")) entry.description = iter->GetAttribute("description");
			if(iter->HasAttribute("cost")) entry.cost = util::lexical_cast<int>(iter->GetAttribute("cost"));
			if(iter->HasAttribute("gold-cost")) entry.gold_cost = util::lexical_cast<int>(iter->GetAttribute("gold-cost"));
			if(iter->HasAttribute("max")) entry.max_level = util::lexical_cast<int>(iter->GetAttribute("max"));
			auto existing = std::find_if(entries.begin(), entries.end(), [&](const RulesetSkill& e) { return e.id == entry.id; });
			if(existing != entries.end()) *existing = entry;
			else entries.push_back(entry);
		}
		set_skills(std::move(entries));
	}
	read_text("traits", "trait", traits_);
	read_text("races", "race", races_);

	if(xml::Element* mabil_elem = elem.FirstChildElement("monster-abilities", false)) {
		std::vector<RulesetMonsterAbility> abilities = monster_abilities_;
		for(xml::Element* iter = mabil_elem->FirstChildElement("monster-ability", false); iter; iter = iter->NextSiblingElement("monster-ability", false)) {
			RulesetMonsterAbility abil;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset monster-ability is missing an id");
			abil.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("name")) abil.name = iter->GetAttribute("name");
			if(iter->HasAttribute("category")) {
				if(!monst_abil_cat_from_name(iter->GetAttribute("category"), abil.category))
					throw std::runtime_error("unknown monster ability category: " + iter->GetAttribute("category"));
			}
			auto existing = std::find_if(abilities.begin(), abilities.end(), [&](const RulesetMonsterAbility& ra) { return ra.id == abil.id; });
			if(existing != abilities.end()) *existing = abil;
			else abilities.push_back(abil);
		}
		set_monster_abilities(std::move(abilities));
	}

	if(xml::Element* abil_elem = elem.FirstChildElement("item-abilities", false)) {
		std::vector<RulesetItemAbility> abilities = item_abilities_;
		for(xml::Element* iter = abil_elem->FirstChildElement("item-ability", false); iter; iter = iter->NextSiblingElement("item-ability", false)) {
			RulesetItemAbility abil;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset item-ability is missing an id");
			abil.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("name")) abil.name = iter->GetAttribute("name");
			if(iter->HasAttribute("category")) {
				if(!abil_cat_from_name(iter->GetAttribute("category"), abil.category))
					throw std::runtime_error("unknown item ability category: " + iter->GetAttribute("category"));
			}
			auto existing = std::find_if(abilities.begin(), abilities.end(), [&](const RulesetItemAbility& ra) { return ra.id == abil.id; });
			if(existing != abilities.end()) *existing = abil;
			else abilities.push_back(abil);
		}
		set_item_abilities(std::move(abilities));
	}

	if(xml::Element* types_elem = elem.FirstChildElement("item-types", false)) {
		std::vector<RulesetItemType> types = item_types_;
		for(xml::Element* iter = types_elem->FirstChildElement("item-type", false); iter; iter = iter->NextSiblingElement("item-type", false)) {
			RulesetItemType type;
			if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset item-type is missing an id");
			type.id = util::lexical_cast<int>(iter->GetAttribute("id"));
			if(iter->HasAttribute("name")) type.name = iter->GetAttribute("name");
			if(iter->HasAttribute("display-name")) type.display_name = iter->GetAttribute("display-name");
			if(iter->HasAttribute("exclusion")) {
				if(!item_cat_from_name(iter->GetAttribute("exclusion"), type.exclusion))
					throw std::runtime_error("unknown item exclusion: " + iter->GetAttribute("exclusion"));
			}
			if(iter->HasAttribute("equip-count")) type.equip_count = util::lexical_cast<int>(iter->GetAttribute("equip-count"));
			if(iter->HasAttribute("num-hands")) type.num_hands = util::lexical_cast<int>(iter->GetAttribute("num-hands"));
			if(iter->HasAttribute("armour")) type.is_armour = iter->GetAttribute("armour") == "true";
			if(iter->HasAttribute("weapon")) type.is_weapon = iter->GetAttribute("weapon") == "true";
			if(iter->HasAttribute("missile")) type.is_missile = iter->GetAttribute("missile") == "true";
			auto existing = std::find_if(types.begin(), types.end(), [&](const RulesetItemType& rt) { return rt.id == type.id; });
			if(existing != types.end()) *existing = type;
			else types.push_back(type);
		}
		set_item_types(std::move(types));
	}

	std::vector<RulesetSpell> spells = spells_;
	xml::Element* spells_elem = elem.FirstChildElement("spells", false);
	if(!spells_elem) return;
	for(xml::Element* iter = spells_elem->FirstChildElement("spell", false); iter; iter = iter->NextSiblingElement("spell", false)) {
		RulesetSpell spell;
		if(!iter->HasAttribute("id")) throw std::runtime_error("ruleset spell is missing an id");
		spell.id = util::lexical_cast<int>(iter->GetAttribute("id"));
		// BoE spells are their own effect; a game may point a new slot at an
		// existing engine effect instead.
		spell.effect = static_cast<eSpell>(spell.id);
		if(iter->HasAttribute("effect-value"))
			spell.effect = static_cast<eSpell>(util::lexical_cast<int>(iter->GetAttribute("effect-value")));
		if(iter->HasAttribute("name")) spell.name = iter->GetAttribute("name");
		if(iter->HasAttribute("cost")) spell.cost = util::lexical_cast<int>(iter->GetAttribute("cost"));
		if(iter->HasAttribute("range")) spell.range = util::lexical_cast<int>(iter->GetAttribute("range"));
		if(iter->HasAttribute("level")) spell.level = util::lexical_cast<int>(iter->GetAttribute("level"));
		if(iter->HasAttribute("type")) {
			if(!skill_from_token(iter->GetAttribute("type"), spell.type))
				throw std::runtime_error("unknown spell type: " + iter->GetAttribute("type"));
		}
		if(iter->HasAttribute("refer")) {
			if(!refers.from_name(iter->GetAttribute("refer"), spell.refer))
				throw std::runtime_error("unknown spell refer: " + iter->GetAttribute("refer"));
		}
		if(iter->HasAttribute("select")) {
			if(!selects.from_name(iter->GetAttribute("select"), spell.need_select))
				throw std::runtime_error("unknown spell select: " + iter->GetAttribute("select"));
		}
		if(iter->HasAttribute("peaceful")) spell.peaceful = iter->GetAttribute("peaceful") == "true";
		if(iter->HasAttribute("target-lock")) spell.target_lock = iter->GetAttribute("target-lock") == "true";
		for(int i = 0; i < 3; i++) {
			if(!iter->HasAttribute(when_names[i])) continue;
			if(iter->GetAttribute(when_names[i]) == "true") spell.when_cast |= (1 << i);
			else spell.when_cast &= ~(1 << i);
		}
		auto existing = std::find_if(spells.begin(), spells.end(), [&](const RulesetSpell& rs) { return rs.id == spell.id; });
		if(existing != spells.end()) *existing = spell;
		else spells.push_back(spell);
	}
	set_spells(std::move(spells));
}

void cRuleset::write_to(xml::Printer& data) const {
	data.OpenElement("ruleset");
	data.PushAttribute("game", game);
	data.PushAttribute("max-party", max_party);
	data.PushAttribute("default-party", default_party);
	data.PushAttribute("mage-slots", mage_slots);
	data.PushAttribute("priest-slots", priest_slots);
	data.PushAttribute("xp-base", xp_base);
	data.PushAttribute("monster-sight", monster_sight);
	data.OpenElement("character");
	data.PushAttribute("start-skill-points", start_skill_points);
	data.PushAttribute("start-skill-level", start_skill_level);
	data.PushAttribute("start-hp", start_hp);
	data.PushAttribute("start-sp", start_sp);
	data.PushAttribute("start-exp-adj", start_exp_adj);
	data.PushAttribute("prefab-skill-points", prefab_skill_points);
	data.PushAttribute("prefab-hp", prefab_hp);
	data.PushAttribute("prefab-sp", prefab_sp);
	data.PushAttribute("prefab-exp-adj", prefab_exp_adj);
	data.CloseElement("character");
	data.PushAttribute("icon-sheet", icon_sheet);
	if(!terrain_abilities_.empty()) {
		data.OpenElement("terrain-abilities");
		for(const RulesetTerrainAbility& abil : terrain_abilities_) {
			data.OpenElement("terrain-ability");
			data.PushAttribute("id", abil.id);
			if(abil.edits_special) data.PushAttribute("edits-special", "true");
			for(int slot = 0; slot < 3; slot++) {
				const RulesetTerrainFlag& flag = abil.flags[slot];
				std::string prefix = "flag-" + std::to_string(slot + 1) + "-";
				if(!flag.picker.empty()) data.PushAttribute(prefix + "picker", flag.picker);
				if(flag.min) data.PushAttribute(prefix + "min", flag.min);
				if(!flag.max.empty()) data.PushAttribute(prefix + "max", flag.max);
				if(!flag.label.empty()) data.PushAttribute(prefix + "label", flag.label);
			}
			data.CloseElement("terrain-ability");
		}
		data.CloseElement("terrain-abilities");
	}
	if(!skill_bonus_.empty() || !shop_cost_mult_.empty()) {
		auto join = [](const std::vector<short>& values) {
			std::string text;
			for(size_t i = 0; i < values.size(); i++) {
				if(i) text += ',';
				text += std::to_string(values[i]);
			}
			return text;
		};
		data.OpenElement("level-tables");
		if(!skill_bonus_.empty()) data.PushAttribute("skill-bonus", join(skill_bonus_));
		if(!shop_cost_mult_.empty()) data.PushAttribute("shop-cost-multiplier", join(shop_cost_mult_));
		data.CloseElement("level-tables");
	}
	if(!alchemy_.empty()) {
		data.OpenElement("alchemy");
		for(const RulesetAlchemy& recipe : alchemy_) {
			data.OpenElement("recipe");
			data.PushAttribute("id", recipe.id);
			if(recipe.value) data.PushAttribute("value", recipe.value);
			if(recipe.difficulty) data.PushAttribute("difficulty", recipe.difficulty);
			if(recipe.ability != eItemAbil::NONE) data.PushAttribute("ability", static_cast<int>(recipe.ability));
			if(recipe.abil_strength) data.PushAttribute("ability-strength", recipe.abil_strength);
			if(recipe.abil_data) data.PushAttribute("ability-data", recipe.abil_data);
			if(recipe.ingred1 != eItemAbil::NONE) data.PushAttribute("ingredient-1", static_cast<int>(recipe.ingred1));
			if(recipe.ingred2 != eItemAbil::NONE) data.PushAttribute("ingredient-2", static_cast<int>(recipe.ingred2));
			if(recipe.use != eItemUse::HELP_ONE) data.PushAttribute("use", static_cast<int>(recipe.use));
			data.CloseElement("recipe");
		}
		data.CloseElement("alchemy");
	}

	auto write_text = [&data](const char* list_tag, const char* item_tag, const std::vector<RulesetTextEntry>& entries) {
		if(entries.empty()) return;
		data.OpenElement(list_tag);
		for(const RulesetTextEntry& entry : entries) {
			data.OpenElement(item_tag);
			data.PushAttribute("id", entry.id);
			if(!entry.name.empty()) data.PushAttribute("name", entry.name);
			if(!entry.description.empty()) data.PushAttribute("description", entry.description);
			if(entry.xp_modifier) data.PushAttribute("xp-modifier", entry.xp_modifier);
			data.CloseElement(item_tag);
		}
		data.CloseElement(list_tag);
	};
	if(!skills_.empty()) {
		data.OpenElement("skills");
		for(const RulesetSkill& entry : skills_) {
			data.OpenElement("skill");
			data.PushAttribute("id", entry.id);
			if(!entry.name.empty()) data.PushAttribute("name", entry.name);
			if(!entry.description.empty()) data.PushAttribute("description", entry.description);
			if(entry.cost) data.PushAttribute("cost", entry.cost);
			if(entry.gold_cost) data.PushAttribute("gold-cost", entry.gold_cost);
			if(entry.max_level) data.PushAttribute("max", entry.max_level);
			data.CloseElement("skill");
		}
		data.CloseElement("skills");
	}
	write_text("traits", "trait", traits_);
	write_text("races", "race", races_);

	if(!monster_abilities_.empty()) {
		data.OpenElement("monster-abilities");
		for(const RulesetMonsterAbility& abil : monster_abilities_) {
			data.OpenElement("monster-ability");
			data.PushAttribute("id", abil.id);
			if(!abil.name.empty()) data.PushAttribute("name", abil.name);
			if(abil.category != eMonstAbilCat::INVALID) data.PushAttribute("category", monst_abil_cat_name(abil.category));
			data.CloseElement("monster-ability");
		}
		data.CloseElement("monster-abilities");
	}
	if(!item_abilities_.empty()) {
		data.OpenElement("item-abilities");
		for(const RulesetItemAbility& abil : item_abilities_) {
			data.OpenElement("item-ability");
			data.PushAttribute("id", abil.id);
			if(!abil.name.empty()) data.PushAttribute("name", abil.name);
			if(abil.category != eItemAbilCat::INVALID) data.PushAttribute("category", abil_cat_name(abil.category));
			data.CloseElement("item-ability");
		}
		data.CloseElement("item-abilities");
	}
	if(!item_types_.empty()) {
		data.OpenElement("item-types");
		for(const RulesetItemType& type : item_types_) {
			data.OpenElement("item-type");
			data.PushAttribute("id", type.id);
			if(!type.name.empty()) data.PushAttribute("name", type.name);
			if(!type.display_name.empty()) data.PushAttribute("display-name", type.display_name);
			if(type.exclusion != eItemCat::MISC) data.PushAttribute("exclusion", item_cat_name(type.exclusion));
			if(type.equip_count) data.PushAttribute("equip-count", type.equip_count);
			if(type.num_hands) data.PushAttribute("num-hands", type.num_hands);
			if(type.is_armour) data.PushAttribute("armour", "true");
			if(type.is_weapon) data.PushAttribute("weapon", "true");
			if(type.is_missile) data.PushAttribute("missile", "true");
			data.CloseElement("item-type");
		}
		data.CloseElement("item-types");
	}
	if(!spells_.empty()) {
		data.OpenElement("spells");
		for(const RulesetSpell& spell : spells_) {
			data.OpenElement("spell");
			data.PushAttribute("id", spell.id);
			if(static_cast<int>(spell.effect) != spell.id) data.PushAttribute("effect-value", static_cast<int>(spell.effect));
			if(!spell.name.empty()) data.PushAttribute("name", spell.name);
			if(spell.type != eSkill::INVALID) data.PushAttribute("type", skill_token(spell.type));
			if(spell.cost) data.PushAttribute("cost", spell.cost);
			if(spell.range) data.PushAttribute("range", spell.range);
			if(spell.level) data.PushAttribute("level", spell.level);
			if(spell.refer != REFER_YES) data.PushAttribute("refer", refers.to_name(spell.refer));
			if(spell.need_select != SELECT_NO) data.PushAttribute("select", selects.to_name(spell.need_select));
			if(spell.peaceful) data.PushAttribute("peaceful", "true");
			if(spell.target_lock) data.PushAttribute("target-lock", "true");
			for(int i = 0; i < 3; i++)
				if(spell.when_cast & (1 << i)) data.PushAttribute(when_names[i], "true");
			data.CloseElement("spell");
		}
		data.CloseElement("spells");
	}
	data.CloseElement("ruleset");
}

// --- the BoE base ruleset -------------------------------------------------

// Function-local so these are constructed on first use. A namespace-scope object
// here is read before its constructor runs when something asks for a spell slot
// from another translation unit's static initialisation.
static cRuleset& mutable_game_ruleset() {
	static cRuleset instance;
	return instance;
}
static std::optional<cRuleset>& mutable_scenario_ruleset() {
	static std::optional<cRuleset> instance;
	return instance;
}
static cRuleset& mutable_active_ruleset() {
	static cRuleset instance;
	return instance;
}

/// Recompute the effective ruleset (game layer + scenario overlay) and rebuild
/// the spell table from it, once per change rather than per lookup.
static void recompute_active_ruleset() {
	cRuleset active = mutable_game_ruleset();
	if(mutable_scenario_ruleset()) active.merge(*mutable_scenario_ruleset());
	mutable_active_ruleset() = std::move(active);
	cSpell::rebuild(mutable_active_ruleset());
	rebuild_item_varieties(mutable_active_ruleset());
	rebuild_item_abilities(mutable_active_ruleset());
	rebuild_monster_abilities(mutable_active_ruleset());
	rebuild_rule_text(mutable_active_ruleset());
	cAlchemy::rebuild(mutable_active_ruleset());
	rebuild_skill_tables(mutable_active_ruleset());
	rebuild_level_tables(mutable_active_ruleset());
}

extern fs::path progDir;  // defined in fileio.cpp; must be at file scope

namespace {
// Where the shipped BoE ruleset may live, in order of preference. The game reads
// it from its data directory; tests and the editors fall back to the source tree
// layout.
std::vector<fs::path> boe_ruleset_candidates() {
	std::vector<fs::path> candidates;
	if(!progDir.empty()) {
		candidates.push_back(progDir/"data"/"games"/"boe"/"ruleset.xml");
		candidates.push_back(progDir/"games"/"boe"/"ruleset.xml");
	}
	for(const char* rel : {"rsrc/games/boe/ruleset.xml", "../rsrc/games/boe/ruleset.xml",
			"../../rsrc/games/boe/ruleset.xml"}) {
		candidates.push_back(fs::current_path()/rel);
	}
	return candidates;
}
} // namespace

const cRuleset& builtin_ruleset() {
	// The BoE base ruleset comes from the data file. Building it from the engine's
	// own tables (which used to happen here) is what the file is meant to replace;
	// the code-built version is only a last-ditch fallback if the file is missing.
	static cRuleset ruleset = [] {
		for(const fs::path& candidate : boe_ruleset_candidates()) {
			if(!fs::exists(candidate)) continue;
			cRuleset loaded;
			std::string err;
			if(load_ruleset_file(candidate, loaded, err)) return loaded;
			std::cerr << "Warning: " << err << std::endl;
		}
		// Nothing to fall back to any more: the numbered rules live in the file.
		// Say so clearly instead of failing later with an out_of_range.
		std::cerr << "error: the BoE base ruleset (games/boe/ruleset.xml) could not be loaded; "
			"the installation is incomplete." << std::endl;
		throw std::runtime_error("missing base ruleset: games/boe/ruleset.xml");
	}();
	return ruleset;
}


const cRuleset& current_ruleset() {
	// Before any profile/scenario is selected this is BoE's defaults (62/62
	// slots, 6 party). Do NOT build it from builtin_ruleset() here — that reads
	// the spell table, and this can be reached during static initialisation of a
	// player while that table is still being constructed.
	return mutable_active_ruleset();
}

void set_game_ruleset(cRuleset ruleset) {
	mutable_game_ruleset() = std::move(ruleset);
	recompute_active_ruleset();
}

void set_scenario_ruleset(std::optional<cRuleset> ruleset) {
	mutable_scenario_ruleset() = std::move(ruleset);
	recompute_active_ruleset();
}

bool load_ruleset_file(const fs::path& path, cRuleset& out, std::string& err) {
	try {
		std::ifstream fin;
		fin.exceptions(std::ios::badbit);
		fin.open(path);
		if(!fin.is_open()) {
			err = "Could not open ruleset file: " + path.string();
			return false;
		}
		// Reuse the engine's XML reader so rulesets follow the same strictness.
		extern xml::Document xmlDocFromStream(std::istream& stream, std::string name);
		xml::Document doc = xmlDocFromStream(fin, path.filename().string());
		xml::Element* root = doc.FirstChildElement();
		std::string tag;
		root->GetValue(&tag);
		if(tag != "ruleset") {
			err = path.filename().string() + ": expected a <ruleset> element";
			return false;
		}
		out.parse_element(*root);
		return true;
	} catch(std::exception& x) {
		err = path.filename().string() + ": " + x.what();
		return false;
	} catch(const std::string& x) {
		// The shared XML reader throws plain strings on some paths.
		err = path.filename().string() + ": " + x;
		return false;
	} catch(...) {
		err = path.filename().string() + ": unreadable ruleset";
		return false;
	}
}

cRuleset load_ruleset_for_game(const fs::path& game_dir) {
	cRuleset ruleset = builtin_ruleset();
	fs::path file = game_dir/"ruleset.xml";
	if(fs::exists(file)) {
		cRuleset over;
		std::string err;
		if(load_ruleset_file(file, over, err)) ruleset.merge(over);
		else std::cerr << "Warning: " << err << " (using the BoE rules for anything it does not define)" << std::endl;
	}
	return ruleset;
}
