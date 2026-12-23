//
//  ruleset.hpp
//  BoE
//
//  The rules a game runs under, as data.
//
//  The engine keeps its enums (eSpell, eSkill, eItemType, ...) as the
//  vocabulary; a ruleset selects and parameterizes entries from them. The BoE
//  ruleset (rsrc/games/boe/ruleset.xml) is the base layer: any other game, or a
//  scenario, only specifies what it changes, and inherits the rest.
//
//  Loaded once into flat arrays so lookups on the hot path stay cheap.
//

#ifndef BOE_GAMEDEF_RULESET_HPP
#define BOE_GAMEDEF_RULESET_HPP

#include <filesystem>
#include <string>
#include <optional>
#include <vector>

#include "tools/xml.hpp"
#include "alchemy.hpp"
#include "scenario/item_abilities.hpp"
#include "scenario/monster_abilities.hpp"
#include "scenario/terrain_abilities.hpp"
#include "scenario/item_variety.hpp"
#include "spell.hpp"

namespace fs = std::filesystem;

/// One spell as the ruleset defines it.
///
/// `effect` is the engine implementation (an existing eSpell value), while `id`
/// is what saves and scenarios store. For BoE they are the same number; a
/// different game can reorder, rename and reprice the same effects.
struct RulesetSpell {
	int id = -1;
	eSpell effect = eSpell::NONE;
	/// Display name override; empty means "use the shared string table".
	std::string name;
	eSkill type = eSkill::INVALID;
	int cost = 0, range = 0, level = 0;
	eSpellRefer refer = REFER_YES;
	eSpellSelect need_select = SELECT_NO;
	int when_cast = 0;
	bool peaceful = false, target_lock = false;

	bool operator==(const RulesetSpell& other) const;
	bool operator!=(const RulesetSpell& other) const { return !(*this == other); }
};

/// One item category as the ruleset defines it. `id` is the engine's eItemType
/// value; everything else is what a different game may change.
struct RulesetItemType {
	int id = -1;
	/// Editor name (the "item-types" string set).
	std::string name;
	/// Player-facing name (the "item-types-display" set); empty means "same as name".
	std::string display_name;
	eItemCat exclusion = eItemCat::MISC;
	int equip_count = 0;  ///< how many of this type can be equipped at once
	int num_hands = 0;    ///< hands needed to use it
	bool is_armour = false, is_weapon = false, is_missile = false;

	bool operator==(const RulesetItemType& other) const;
	bool operator!=(const RulesetItemType& other) const { return !(*this == other); }
};

/// One item ability as the ruleset defines it. `id` is the engine's eItemAbil
/// value and `category` is what the editor groups it under; the behaviour stays
/// in the engine.
struct RulesetItemAbility {
	int id = -1;
	std::string name;
	eItemAbilCat category = eItemAbilCat::INVALID;

	bool operator==(const RulesetItemAbility& other) const;
	bool operator!=(const RulesetItemAbility& other) const { return !(*this == other); }
};

/// One alchemy recipe. Recipes have no names of their own (the potion item they
/// produce is named by the scenario); what a game may change is the numbers.
struct RulesetAlchemy {
	int id = -1;
	short value = 0;
	int difficulty = 0;
	eItemAbil ability = eItemAbil::NONE;
	unsigned abil_strength = 0;
	unsigned abil_data = 0;  ///< raw uItemAbilData value (status/spell/damage/race/skill)
	eItemAbil ingred1 = eItemAbil::NONE, ingred2 = eItemAbil::NONE;
	eItemUse use = eItemUse::HELP_ONE;

	bool operator==(const RulesetAlchemy& other) const;
	bool operator!=(const RulesetAlchemy& other) const { return !(*this == other); }
};

/// One of a terrain ability's three flag slots: what the editor offers for it,
/// the accepted range, and the message shown when the value is rejected. An
/// empty `picker` means "no button for this flag".
struct RulesetTerrainFlag {
	std::string picker;  ///< none|terrain|sound|damage|status|graphic|direction|tiny-icon
	int min = 0;
	/// Upper bound: a number, or a token resolved against the scenario
	/// ("terrain-count", "special-global", "special-local").
	std::string max;
	std::string label;   ///< validation message; empty means "use the ter-flagN string"

	bool operator==(const RulesetTerrainFlag& other) const {
		return picker == other.picker && min == other.min && max == other.max && label == other.label;
	}
};

/// A terrain special ability: which of its flags the editor exposes and how.
struct RulesetTerrainAbility {
	int id = -1;
	std::array<RulesetTerrainFlag, 3> flags;
	bool edits_special = false;  ///< show the "edit special" button

	bool operator==(const RulesetTerrainAbility& other) const {
		return id == other.id && edits_special == other.edits_special && flags == other.flags;
	}
	bool operator!=(const RulesetTerrainAbility& other) const { return !(*this == other); }
};

/// A skill: display text plus the advancement rules (what it costs to raise it,
/// in skill points and gold, and how high it may go).
struct RulesetSkill {
	int id = -1;
	std::string name;
	std::string description;
	int cost = 0, gold_cost = 0, max_level = 0;

	bool operator==(const RulesetSkill& other) const;
	bool operator!=(const RulesetSkill& other) const { return !(*this == other); }
};

/// A ruleset entry that is just an id plus display text. Skills, traits and
/// races all have this shape (and today all live in the same shifted string
/// table, which the data file spells out explicitly instead).
struct RulesetTextEntry {
	int id = -1;
	std::string name;
	std::string description;
	/// Experience-per-level modifier (used by races and traits).
	int xp_modifier = 0;

	bool operator==(const RulesetTextEntry& other) const;
	bool operator!=(const RulesetTextEntry& other) const { return !(*this == other); }
};

/// One monster ability as the ruleset defines it. `id` is the engine's
/// eMonstAbil value, `category` is what the editor groups it under, and the
/// behaviour lives in the engine.
struct RulesetMonsterAbility {
	int id = -1;
	std::string name;
	eMonstAbilCat category = eMonstAbilCat::INVALID;

	bool operator==(const RulesetMonsterAbility& other) const;
	bool operator!=(const RulesetMonsterAbility& other) const { return !(*this == other); }
};

class cRuleset {
	std::vector<RulesetSpell> spells_;
	std::vector<RulesetItemType> item_types_;
	std::vector<RulesetItemAbility> item_abilities_;
	std::vector<RulesetMonsterAbility> monster_abilities_;
	std::vector<RulesetSkill> skills_;
	std::vector<RulesetTextEntry> traits_, races_;
	std::vector<RulesetAlchemy> alchemy_;
	std::vector<short> skill_bonus_, shop_cost_mult_;
	std::vector<RulesetTerrainAbility> terrain_abilities_;
	void reindex();

public:
	/// Engine profile this ruleset belongs to ("boe", "exile1", ...).
	std::string game = "boe";
	unsigned max_party = 6;
	unsigned default_party = 6;
	/// How many spellbook slots each class has. BoE: 62 mage, 62 priest.
	unsigned mage_slots = 62;
	unsigned priest_slots = 62;
	/// Base experience needed per level, before race/trait modifiers.
	int xp_base = 100;
	/// How far a monster or NPC can notice the party, in tiles. Defaults to the
	/// party's own view radius (the terrain view is 13x13, i.e. 6 tiles out), so
	/// enemies do not home in on a party they could not possibly see.
	int monster_sight = 6;

	// --- character creation ------------------------------------------------
	/// What a freshly created PC starts with.
	int start_skill_points = 65;
	int start_skill_level = 1;
	int start_hp = 6;
	int start_sp = 0;
	int start_exp_adj = 100;
	/// What a "prefab" (ready-made) party member starts with.
	int prefab_skill_points = 60;
	int prefab_hp = 60;
	int prefab_sp = 90;
	int prefab_exp_adj = 50;
	/// Graphics resource holding the character icons. How many it holds is
	/// derived from the sheet, not declared here.
	std::string icon_sheet = "pcs";

	// --- spells -----------------------------------------------------------
	void set_spells(std::vector<RulesetSpell> spells);
	const std::vector<RulesetSpell>& spells() const { return spells_; }
	const RulesetSpell* find_spell(int id) const;
	/// Slot number of a spell inside its class (0-based), or -1.
	int spell_slot(eSpell spell) const;

	// --- item types -------------------------------------------------------
	void set_item_types(std::vector<RulesetItemType> types);
	const std::vector<RulesetItemType>& item_types() const { return item_types_; }
	const RulesetItemType* find_item_type(int id) const;

	// --- item abilities ---------------------------------------------------
	void set_item_abilities(std::vector<RulesetItemAbility> abilities);
	const std::vector<RulesetItemAbility>& item_abilities() const { return item_abilities_; }
	const RulesetItemAbility* find_item_ability(int id) const;

	// --- monster abilities --------------------------------------------------
	void set_monster_abilities(std::vector<RulesetMonsterAbility> abilities);
	const std::vector<RulesetMonsterAbility>& monster_abilities() const { return monster_abilities_; }
	const RulesetMonsterAbility* find_monster_ability(int id) const;

	// --- skills, traits, races (id + display text) -------------------------
	void set_skills(std::vector<RulesetSkill> entries);
	void set_traits(std::vector<RulesetTextEntry> entries);
	void set_races(std::vector<RulesetTextEntry> entries);
	const std::vector<RulesetSkill>& skills() const { return skills_; }
	const std::vector<RulesetTextEntry>& traits() const { return traits_; }
	const std::vector<RulesetTextEntry>& races() const { return races_; }
	const RulesetSkill* find_skill(int id) const;
	const RulesetTextEntry* find_trait(int id) const;
	const RulesetTextEntry* find_race(int id) const;

	// --- alchemy ----------------------------------------------------------
	void set_alchemy(std::vector<RulesetAlchemy> recipes);
	const std::vector<RulesetAlchemy>& alchemy() const { return alchemy_; }
	const RulesetAlchemy* find_alchemy(int id) const;

	// --- level-indexed tables (not per-item) -------------------------------
	void set_skill_bonus(std::vector<short> values) { skill_bonus_ = std::move(values); }
	void set_shop_cost_mult(std::vector<short> values) { shop_cost_mult_ = std::move(values); }
	const std::vector<short>& skill_bonus() const { return skill_bonus_; }
	const std::vector<short>& shop_cost_mult() const { return shop_cost_mult_; }

	// --- terrain abilities -------------------------------------------------
	void set_terrain_abilities(std::vector<RulesetTerrainAbility> abilities);
	const std::vector<RulesetTerrainAbility>& terrain_abilities() const { return terrain_abilities_; }
	const RulesetTerrainAbility* find_terrain_ability(int id) const;

	// --- layers -----------------------------------------------------------
	/// Apply `over` on top of this ruleset: scalars replace, spells replace by id.
	void merge(const cRuleset& over);

	bool operator==(const cRuleset& other) const;
	bool operator!=(const cRuleset& other) const { return !(*this == other); }

	// --- io ---------------------------------------------------------------
	/// Parse a `<ruleset>` element's children (does not touch attributes of the
	/// element itself, which is done by parse_element()).
	void read_from(const xml::Element& elem);
	void write_to(xml::Printer& data) const;

	/// Parse a whole `<ruleset>` element, including its attributes.
	void parse_element(const xml::Element& elem);
};

/// The ruleset the engine is currently running with: the selected game's
/// ruleset with the current scenario's overlay applied.
const cRuleset& current_ruleset();
/// Set the game profile's ruleset (called once when a profile is selected).
void set_game_ruleset(cRuleset ruleset);
/// Apply (or clear, with nullopt) the current scenario's ruleset overlay.
void set_scenario_ruleset(std::optional<cRuleset> ruleset);

/// The BoE base ruleset, generated from the engine's own definitions.
const cRuleset& builtin_ruleset();

/// Load a ruleset XML file; returns false and fills `err` on failure.
bool load_ruleset_file(const fs::path& path, cRuleset& out, std::string& err);

/// BoE base + the profile's own ruleset (if it has one).
cRuleset load_ruleset_for_game(const fs::path& game_dir);

#endif
