//
//  ruleset.cpp
//  BoE
//
//  The rules are data now: rsrc/games/boe/ruleset.xml is the base ruleset, and
//  another game or scenario overrides only what it changes. These tests keep the
//  data file honest against the engine it is supposed to describe, and pin the
//  inheritance rules that make layered rulesets safe.
//

#include <filesystem>
#include <fstream>

#include "catch.hpp"
#include "fileio/resmgr/res_strings.hpp"
#include "gamedef/ruleset.hpp"
#include "scenario/item_abilities.hpp"
#include "scenario/monster_abilities.hpp"
#include "alchemy.hpp"
#include "scenario/shop.hpp"
#include "scenario/rules_text.hpp"
#include "scenario/scenario.hpp"
#include "universe/pc.hpp"
#include "spell.hpp"
#include "tools/xml.hpp"
#include "utility.hpp"

extern xml::Document xmlDocFromStream(std::istream& stream, std::string name);
extern void readScenarioFromXml(xml::Document&& data, cScenario& scenario);
extern void writeScenarioToXml(xml::Printer&& data, cScenario& scenario);

static fs::path boe_ruleset_path() {
	return fs::current_path()/".."/"rsrc"/"games"/"boe"/"ruleset.xml";
}


static cRuleset load_overrides(const fs::path& path) {
	cRuleset over;
	std::string err;
	REQUIRE(load_ruleset_file(path, over, err));
	CAPTURE(err);
	return over;
}

TEST_CASE("The engine's base ruleset comes from the shipped data file") {
	REQUIRE(fs::exists(boe_ruleset_path()));
	cRuleset over = load_overrides(boe_ruleset_path());
	const cRuleset& engine = builtin_ruleset();

	// builtin_ruleset() loads games/boe/ruleset.xml, so the two must agree
	// exactly; this catches the file being unreachable and silently falling back.
	CHECK(over == engine);
	CHECK(over.spells().size() == 147);
	CHECK(over.max_party == engine.max_party);
	CHECK(over.icon_sheet == engine.icon_sheet);

	// Merging the file over the engine's copy is a no-op, i.e. nothing else
	// contributes rules.
	cRuleset merged = engine;
	merged.merge(over);
	CHECK(merged == engine);

	// Spot-check that the file is not trivially empty in some field.
	const RulesetSpell* light = over.find_spell(0);
	REQUIRE(light != nullptr);
	CHECK(light->effect == eSpell::LIGHT);
	CHECK(light->type == eSkill::MAGE_SPELLS);
	CHECK(light->cost == 1);
	const RulesetSpell* heal = over.find_spell(static_cast<int>(eSpell::HEAL));
	REQUIRE(heal != nullptr);
	CHECK(heal->type == eSkill::PRIEST_SPELLS);

	// Every spell is named, and the names match what the game displays today
	// (the shared string table), so externalizing them changed nothing visible.
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	for(const RulesetSpell& spell : over.spells()) {
		CAPTURE(spell.id);
		CHECK_FALSE(spell.name.empty());
		CHECK(spell.name == get_str("magic-names", spell.id + 1));
	}
	ResMgr::strings.popPath();
}

TEST_CASE("The runtime spell table is built from the ruleset") {
	// This is the point of the whole exercise: renaming or repricing a spell is a
	// data change. Save the active ruleset and put it back afterwards.
	cRuleset saved = current_ruleset();
	cRuleset from_data = load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe");
	set_game_ruleset(from_data);
	REQUIRE((*eSpell::LIGHT).name() == "Light");

	cRuleset changed = from_data;
	std::vector<RulesetSpell> spells = changed.spells();
	for(RulesetSpell& spell : spells) {
		if(spell.id != static_cast<int>(eSpell::LIGHT)) continue;
		spell.name = "Radiance";
		spell.cost = 9;
		spell.range = 42;
	}
	changed.set_spells(std::move(spells));
	set_game_ruleset(changed);

	CHECK((*eSpell::LIGHT).name() == "Radiance");
	CHECK((*eSpell::LIGHT).cost == 9);
	CHECK((*eSpell::LIGHT).range == 42);
	// Spells the ruleset didn't touch are unchanged.
	CHECK((*eSpell::FIREBALL).name() == "Fireball");

	set_game_ruleset(from_data);
	CHECK((*eSpell::LIGHT).name() == "Light");
	CHECK((*eSpell::LIGHT).cost == 1);
	(void)saved;
}

TEST_CASE("A profile's ruleset.xml layers over the BoE base") {
	// This is the exact path set_current_game_def() uses at profile selection.
	cRuleset layered = load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe");
	CHECK(layered == builtin_ruleset());
	CHECK(layered.spells().size() == builtin_ruleset().spells().size());
	// The data file is where names come from, so they are now present.
	CHECK(layered.find_spell(0)->name == "Light");

	// A profile without a ruleset.xml inherits BoE untouched.
	cRuleset inherited = load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"exile1");
	CHECK(inherited == builtin_ruleset());
}

TEST_CASE("A game ruleset inherits everything it does not override") {
	cRuleset base = builtin_ruleset();
	size_t spell_count = base.spells().size();

	cRuleset over;
	over.max_party = 8;
	over.game = "exile1";
	RulesetSpell fireball;
	fireball.id = static_cast<int>(eSpell::FIREBALL);
	fireball.effect = eSpell::FIREBALL;
	fireball.type = eSkill::MAGE_SPELLS;
	fireball.name = "Exile Fireball";
	fireball.cost = 2;
	fireball.range = 5;
	fireball.level = 2;
	over.set_spells({fireball});

	base.merge(over);
	CHECK(base.game == "exile1");
	CHECK(base.max_party == 8);
	// The override replaced one spell and inherited the rest.
	CHECK(base.spells().size() == spell_count);
	const RulesetSpell* replaced = base.find_spell(static_cast<int>(eSpell::FIREBALL));
	REQUIRE(replaced != nullptr);
	CHECK(replaced->name == "Exile Fireball");
	CHECK(replaced->cost == 2);
	CHECK(replaced->range == 5);
	// A spell the override said nothing about keeps BoE's definition, name included.
	const RulesetSpell* untouched = base.find_spell(static_cast<int>(eSpell::LIGHT));
	REQUIRE(untouched != nullptr);
	CHECK(untouched->name == "Light");
	CHECK(untouched->cost == 1);
}

TEST_CASE("A ruleset survives a write/read round-trip") {
	cRuleset original;
	original.game = "exile2";
	original.max_party = 7;
	original.default_party = 5;
	original.icon_sheet = "exile_icons";
	RulesetSpell spark;
	spark.id = 3;
	spark.effect = eSpell::SPARK;
	spark.name = "Zap";
	spark.type = eSkill::MAGE_SPELLS;
	spark.cost = 4;
	spark.range = 9;
	spark.level = 3;
	spark.refer = REFER_TARGET;
	spark.need_select = SELECT_ACTIVE;
	spark.when_cast = WHEN_COMBAT | WHEN_TOWN;
	spark.peaceful = true;
	spark.target_lock = true;
	original.set_spells({spark});

	fs::path out = "junk/ruleset_rt.xml";
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(out);
		xml::Printer data("ruleset", fout);
		original.write_to(data);
	}

	cRuleset loaded;
	std::string err;
	REQUIRE(load_ruleset_file(out, loaded, err));
	CAPTURE(err);
	CHECK(loaded.game == original.game);
	CHECK(loaded.max_party == original.max_party);
	CHECK(loaded.default_party == original.default_party);
	CHECK(loaded.icon_sheet == original.icon_sheet);
	REQUIRE(loaded.spells().size() == 1);
	CHECK(loaded.spells()[0] == original.spells()[0]);
}

TEST_CASE("Spell capacities come from the ruleset") {
	cRuleset saved = load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe");
	cRuleset small = saved;
	small.mage_slots = 20;
	small.priest_slots = 14;
	set_game_ruleset(small);

	CHECK(cSpell::mage_slots() == 20);
	CHECK(cSpell::priest_slots() == 14);
	// Slots past the capacity do not resolve, so nothing can cast them.
	CHECK(cSpell::fromNum(eSkill::MAGE_SPELLS, 19) == eSpell(19));
	CHECK(cSpell::fromNum(eSkill::MAGE_SPELLS, 20) == eSpell::NONE);
	CHECK(cSpell::fromNum(eSkill::PRIEST_SPELLS, 13) == eSpell(113));
	CHECK(cSpell::fromNum(eSkill::PRIEST_SPELLS, 14) == eSpell::NONE);

	// A new character's spellbook is sized from the ruleset, not from 62.
	{
		cPlayer pc(no_party);
		CHECK(pc.mage_spells.size() == 20);
		CHECK(pc.priest_spells.size() == 14);
	}

	// Restore: other tests (and the game) expect the BoE data ruleset.
	set_game_ruleset(saved);
	CHECK(cSpell::mage_slots() == 62);
}

TEST_CASE("Ruleset lookup finds spells and reports unknown ones") {
	const cRuleset& ruleset = builtin_ruleset();
	REQUIRE(ruleset.find_spell(static_cast<int>(eSpell::LIGHT)) != nullptr);
	CHECK(ruleset.find_spell(9999) == nullptr);
	CHECK(ruleset.spell_slot(eSpell::LIGHT) >= 0);
	CHECK(ruleset.spell_slot(eSpell::NONE) == -1);
}

TEST_CASE("A scenario can carry its own ruleset, and the format says so") {
	cScenario scen;
	scen.scen_name = "Ruleset Scenario";
	scen.campaign_id = "test-campaign";
	scen.reset_version();
	REQUIRE_FALSE(scen.ruleset.has_value());

	fs::path plain = "junk/scen_no_ruleset.xml";
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(plain);
		writeScenarioToXml(xml::Printer("scen.xml", fout), scen);
	}
	{
		// No ruleset: stays on the current format and has no <ruleset> element.
		std::ifstream fin;
		fin.exceptions(std::ios::badbit);
		fin.open(plain);
		xml::Document doc = xmlDocFromStream(fin, "scen_no_ruleset.xml");
		CHECK(doc.FirstChildElement()->GetAttribute("boes") == "2.0.0");
		CHECK(doc.FirstChildElement()->FirstChildElement("ruleset", false) == nullptr);
	}

	// Give it a ruleset overlay, and the format marker must move to 3.
	cRuleset over;
	over.game = "exile1";
	over.max_party = 5;
	RulesetSpell light;
	light.id = static_cast<int>(eSpell::LIGHT);
	light.effect = eSpell::LIGHT;
	light.type = eSkill::MAGE_SPELLS;
	light.name = "Searing Light";
	light.cost = 2;
	over.set_spells({light});
	scen.ruleset = over;
	scen.reset_version();

	fs::path with_ruleset = "junk/scen_with_ruleset.xml";
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(with_ruleset);
		writeScenarioToXml(xml::Printer("scen.xml", fout), scen);
	}
	{
		std::ifstream fin;
		fin.exceptions(std::ios::badbit);
		fin.open(with_ruleset);
		xml::Document doc = xmlDocFromStream(fin, "scen_with_ruleset.xml");
		CHECK(doc.FirstChildElement()->GetAttribute("boes") == "3.0.0");
	}

	// And it survives a read.
	cScenario loaded;
	std::ifstream fin;
	fin.exceptions(std::ios::badbit);
	fin.open(with_ruleset);
	REQUIRE_NOTHROW(readScenarioFromXml(xmlDocFromStream(fin, "scen_with_ruleset.xml"), loaded));
	REQUIRE(loaded.ruleset.has_value());
	CHECK(loaded.ruleset->game == "exile1");
	CHECK(loaded.ruleset->max_party == 5);
	const RulesetSpell* spell = loaded.ruleset->find_spell(static_cast<int>(eSpell::LIGHT));
	REQUIRE(spell != nullptr);
	CHECK(spell->name == "Searing Light");
	CHECK(spell->cost == 2);
}

TEST_CASE("A scenario's ruleset layers over the game's, and can be cleared") {
	cRuleset game = load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe");
	set_game_ruleset(game);
	CHECK((*eSpell::LIGHT).name() == "Light");
	CHECK(cSpell::mage_slots() == 62);

	cRuleset over;
	over.mage_slots = 30;
	RulesetSpell light;
	light.id = static_cast<int>(eSpell::LIGHT);
	light.effect = eSpell::LIGHT;
	light.type = eSkill::MAGE_SPELLS;
	light.name = "Exile Light";
	over.set_spells({light});
	set_scenario_ruleset(over);

	// Scenario values win, game values fill the gaps.
	CHECK((*eSpell::LIGHT).name() == "Exile Light");
	CHECK(cSpell::mage_slots() == 30);
	CHECK((*eSpell::FIREBALL).name() == "Fireball");

	// Clearing the overlay returns to the game profile's rules.
	set_scenario_ruleset(std::nullopt);
	CHECK((*eSpell::LIGHT).name() == "Light");
	CHECK(cSpell::mage_slots() == 62);
}

TEST_CASE("The BoE ruleset's item categories match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.item_types().size() == 28);
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	for(const RulesetItemType& type : over.item_types()) {
		CAPTURE(type.id);
		const item_variety_t& info = *static_cast<eItemType>(type.id);
		CHECK(info.equip_count == type.equip_count);
		CHECK(info.num_hands == type.num_hands);
		CHECK(static_cast<int>(info.exclusion) == static_cast<int>(type.exclusion));
		CHECK(info.is_armour == type.is_armour);
		CHECK(info.is_weapon == type.is_weapon);
		CHECK(info.is_missile == type.is_missile);
		// Names match the two string sets the game uses today.
		CHECK(type.name == get_str("item-types", type.id + 1));
		std::string display = type.display_name.empty() ? type.name : type.display_name;
		CHECK(display == get_str("item-types-display", type.id + 1));
	}
	ResMgr::strings.popPath();
}

TEST_CASE("Item categories come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK((*eItemType::TWO_HANDED).equip_count == 1);
	CHECK((*eItemType::TWO_HANDED).num_hands == 2);
	// The two name sets differ for a few categories, and the ruleset carries both.
	CHECK(item_type_name(eItemType::NON_USE_OBJECT) == "Non-Use Object");
	CHECK(item_type_name(eItemType::NON_USE_OBJECT, true) == "Gem, Stone, Etc.");

	cRuleset over;
	RulesetItemType great;
	great.id = static_cast<int>(eItemType::TWO_HANDED);
	great.equip_count = 2;
	great.num_hands = 2;
	great.is_weapon = true;
	great.exclusion = eItemCat::HANDS;
	great.name = "Great Weapon";
	over.set_item_types({great});
	set_scenario_ruleset(over);

	CHECK((*eItemType::TWO_HANDED).equip_count == 2);
	CHECK(item_type_name(eItemType::TWO_HANDED) == "Great Weapon");
	CHECK(item_type_name(eItemType::TWO_HANDED, true) == "Great Weapon");
	// Categories the overlay did not mention keep BoE behaviour.
	CHECK((*eItemType::RING).equip_count == 2);

	// Clearing the overlay restores the game's rules.
	set_scenario_ruleset(std::nullopt);
	CHECK((*eItemType::TWO_HANDED).equip_count == 1);
	CHECK(item_type_name(eItemType::TWO_HANDED) == "2-Handed weapon");
}

TEST_CASE("The BoE ruleset's item abilities match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.item_abilities().size() > 100);
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	for(const RulesetItemAbility& abil : over.item_abilities()) {
		CAPTURE(abil.id);
		// Grouping matches the engine's built-in ranges...
		CHECK(abil.category == builtin_item_ability_category(static_cast<eItemAbil>(abil.id)));
		// ...and the names match the string table, which is 1-based by ability id.
		std::string expected = get_str("item-abilities", abil.id);
		CHECK(abil.name == expected);
	}
	ResMgr::strings.popPath();
}

TEST_CASE("Item abilities come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK(getItemAbilCategory(eItemAbil::DAMAGING_WEAPON) == eItemAbilCat::WEAPON);
	CHECK(getItemAbilCategory(eItemAbil::CAST_SPELL) == eItemAbilCat::USABLE);
	CHECK(getItemAbilCategory(eItemAbil::HOLLY) == eItemAbilCat::REAGENT);
	// The name table is 1-based by ability id: 150 is Holly/Toadstool.
	CHECK(item_ability_name(eItemAbil::HOLLY) == "Holly/Toadstool");

	cRuleset over;
	RulesetItemAbility abil;
	abil.id = static_cast<int>(eItemAbil::CAST_SPELL);
	abil.name = "Channel";
	abil.category = eItemAbilCat::GENERAL;
	over.set_item_abilities({abil});
	set_scenario_ruleset(over);

	CHECK(item_ability_name(eItemAbil::CAST_SPELL) == "Channel");
	CHECK(getItemAbilCategory(eItemAbil::CAST_SPELL) == eItemAbilCat::GENERAL);
	// Abilities the overlay did not mention keep BoE grouping and names.
	CHECK(getItemAbilCategory(eItemAbil::HOLLY) == eItemAbilCat::REAGENT);

	set_scenario_ruleset(std::nullopt);
	CHECK(getItemAbilCategory(eItemAbil::CAST_SPELL) == eItemAbilCat::USABLE);
	CHECK(item_ability_name(eItemAbil::CAST_SPELL) == "Cast spell");
}

TEST_CASE("The BoE ruleset's monster abilities match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.monster_abilities().size() == 23);
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	for(const RulesetMonsterAbility& abil : over.monster_abilities()) {
		CAPTURE(abil.id);
		CHECK(abil.category == builtin_monst_ability_category(static_cast<eMonstAbil>(abil.id)));
		// Names live at id + 79 in the shared string table today.
		CHECK(abil.name == get_str("monster-abilities", 79 + abil.id));
	}
	ResMgr::strings.popPath();
}

TEST_CASE("Monster abilities come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK(getMonstAbilCategory(eMonstAbil::DAMAGE) == eMonstAbilCat::GENERAL);
	CHECK(getMonstAbilCategory(eMonstAbil::SUMMON) == eMonstAbilCat::SUMMON);
	CHECK(monster_ability_name(eMonstAbil::SUMMON) == "Summon aid");

	cRuleset over;
	RulesetMonsterAbility abil;
	abil.id = static_cast<int>(eMonstAbil::SUMMON);
	abil.name = "Call Allies";
	abil.category = eMonstAbilCat::SPECIAL;
	over.set_monster_abilities({abil});
	set_scenario_ruleset(over);

	CHECK(monster_ability_name(eMonstAbil::SUMMON) == "Call Allies");
	CHECK(getMonstAbilCategory(eMonstAbil::SUMMON) == eMonstAbilCat::SPECIAL);
	// Untouched abilities keep BoE grouping and names.
	CHECK(getMonstAbilCategory(eMonstAbil::DAMAGE) == eMonstAbilCat::GENERAL);

	set_scenario_ruleset(std::nullopt);
	CHECK(getMonstAbilCategory(eMonstAbil::SUMMON) == eMonstAbilCat::SUMMON);
	CHECK(monster_ability_name(eMonstAbil::SUMMON) == "Summon aid");
}

// --- coverage for the loader itself and for inheritance from files ----------

static const char* const XML_DECL = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"no\"?>\n";

static std::pair<bool, std::string> try_load(const std::string& name, const std::string& body) {
	fs::path path = "junk/";
	path += name;
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(path);
		fout << XML_DECL << body;
	}
	cRuleset out;
	std::string err;
	bool ok = load_ruleset_file(path, out, err);
	return {ok, err};
}

TEST_CASE("A malformed ruleset is rejected with a message, not a crash") {
	SECTION("missing file") {
		cRuleset out;
		std::string err;
		CHECK_FALSE(load_ruleset_file("junk/does-not-exist.xml", out, err));
		CHECK_FALSE(err.empty());
	}
	SECTION("wrong root element") {
		auto [ok, err] = try_load("bad_root.xml", "<scenario/>");
		CHECK_FALSE(ok);
		CHECK(err.find("ruleset") != std::string::npos);
	}
	SECTION("malformed XML") {
		auto [ok, err] = try_load("bad_xml.xml", "<ruleset game=\"boe\"><spells>");
		CHECK_FALSE(ok);
		CHECK_FALSE(err.empty());
	}
	SECTION("spell with no id") {
		auto [ok, err] = try_load("bad_spell.xml",
			"<ruleset><spells><spell cost=\"3\"/></spells></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("id") != std::string::npos);
	}
	SECTION("unknown spell type") {
		auto [ok, err] = try_load("bad_type.xml",
			"<ruleset><spells><spell id=\"1\" type=\"SORCERY\"/></spells></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("SORCERY") != std::string::npos);
	}
	SECTION("unknown spell refer mode") {
		auto [ok, err] = try_load("bad_refer.xml",
			"<ruleset><spells><spell id=\"1\" refer=\"SIDEWAYS\"/></spells></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("SIDEWAYS") != std::string::npos);
	}
	SECTION("unknown item category") {
		auto [ok, err] = try_load("bad_item_cat.xml",
			"<ruleset><item-types><item-type id=\"1\" exclusion=\"ELBOW\"/></item-types></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("ELBOW") != std::string::npos);
	}
	SECTION("unknown item ability category") {
		auto [ok, err] = try_load("bad_abil_cat.xml",
			"<ruleset><item-abilities><item-ability id=\"1\" category=\"MYSTIC\"/></item-abilities></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("MYSTIC") != std::string::npos);
	}
	SECTION("unknown monster ability category") {
		auto [ok, err] = try_load("bad_monst_cat.xml",
			"<ruleset><monster-abilities><monster-ability id=\"1\" category=\"DANCE\"/></monster-abilities></ruleset>");
		CHECK_FALSE(ok);
		CHECK(err.find("DANCE") != std::string::npos);
	}
}

TEST_CASE("A ruleset round-trips every catalogue") {
	cRuleset original;
	original.game = "exile3";
	original.max_party = 5;
	original.default_party = 4;
	original.mage_slots = 30;
	original.priest_slots = 25;
	original.icon_sheet = "exile_pcs";

	RulesetSpell spell;
	spell.id = 7;
	spell.effect = eSpell::FIREBALL;
	spell.name = "Burning Sphere";
	spell.type = eSkill::MAGE_SPELLS;
	spell.cost = 6;
	spell.range = 11;
	spell.level = 4;
	spell.refer = REFER_TARGET;
	spell.need_select = SELECT_ACTIVE;
	spell.when_cast = WHEN_COMBAT | WHEN_OUTDOORS;
	spell.peaceful = true;
	spell.target_lock = true;
	original.set_spells({spell});

	RulesetItemType type;
	type.id = static_cast<int>(eItemType::BOW);
	type.name = "Great Bow";
	type.display_name = "Longbow";
	type.exclusion = eItemCat::MISSILE_WEAPON;
	type.equip_count = 1;
	type.num_hands = 2;
	type.is_weapon = true;
	original.set_item_types({type});

	RulesetItemAbility abil;
	abil.id = static_cast<int>(eItemAbil::CAST_SPELL);
	abil.name = "Release Magic";
	abil.category = eItemAbilCat::USABLE;
	original.set_item_abilities({abil});

	RulesetMonsterAbility monst;
	monst.id = static_cast<int>(eMonstAbil::RAY_HEAT);
	monst.name = "Scorching Ray";
	monst.category = eMonstAbilCat::SPECIAL;
	original.set_monster_abilities({monst});

	fs::path out = "junk/ruleset_full_rt.xml";
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(out);
		xml::Printer data("ruleset", fout);
		original.write_to(data);
	}
	cRuleset loaded;
	std::string err;
	REQUIRE(load_ruleset_file(out, loaded, err));
	// Named fields, and the equality operator covers every catalogue at once.
	CHECK(loaded.game == "exile3");
	CHECK(loaded.max_party == 5);
	CHECK(loaded.mage_slots == 30);
	CHECK(loaded.icon_sheet == "exile_pcs");
	CHECK(loaded.spells() == original.spells());
	CHECK(loaded.item_types() == original.item_types());
	CHECK(loaded.item_abilities() == original.item_abilities());
	CHECK(loaded.monster_abilities() == original.monster_abilities());
	CHECK(loaded == original);
}

TEST_CASE("A partial ruleset file inherits everything else from BoE") {
	fs::path dir = "junk/partial_profile";
	fs::create_directories(dir);
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(dir/"ruleset.xml");
		fout << XML_DECL
			<< "<ruleset game=\"exile1\" max-party=\"4\">\n"
			<< "  <spells><spell id=\"0\" name=\"Sparkle\" cost=\"1\"/></spells>\n"
			<< "</ruleset>\n";
	}
	cRuleset loaded = load_ruleset_for_game(dir);
	CHECK(loaded.game == "exile1");
	CHECK(loaded.max_party == 4);
	// The one spell it names is overridden...
	const RulesetSpell* light = loaded.find_spell(0);
	REQUIRE(light != nullptr);
	CHECK(light->name == "Sparkle");
	// ...and everything else still comes from BoE.
	CHECK(loaded.spells().size() == builtin_ruleset().spells().size());
	CHECK(loaded.item_types().size() == builtin_ruleset().item_types().size());
	CHECK(loaded.monster_abilities().size() == builtin_ruleset().monster_abilities().size());
	const RulesetSpell* fireball = loaded.find_spell(static_cast<int>(eSpell::FIREBALL));
	REQUIRE(fireball != nullptr);
	CHECK(fireball->cost == builtin_ruleset().find_spell(static_cast<int>(eSpell::FIREBALL))->cost);
}

TEST_CASE("Names fall back to the string table when the ruleset omits them") {
	// The oracle has no names, which is exactly the "ruleset said nothing" case.
	set_game_ruleset(builtin_ruleset());
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	CHECK(item_type_name(eItemType::BOW) == get_str("item-types", static_cast<int>(eItemType::BOW) + 1));
	CHECK(item_ability_name(eItemAbil::HOLLY) == get_str("item-abilities", static_cast<int>(eItemAbil::HOLLY)));
	CHECK(monster_ability_name(eMonstAbil::SUMMON) == get_str("monster-abilities", 79 + static_cast<int>(eMonstAbil::SUMMON)));
	ResMgr::strings.popPath();
	// Leave the game ruleset as the data one for anything that runs afterwards.
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
}

TEST_CASE("A broken profile ruleset falls back to BoE instead of failing to start") {
	// A profile that ships a corrupt ruleset.xml must still be playable: the game
	// loads, with BoE rules for anything the file does not define.
	fs::path dir = "junk/broken_profile";
	fs::create_directories(dir);
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(dir/"ruleset.xml");
		fout << XML_DECL << "<ruleset><spells><spell cost=\"1\"/></spells></ruleset>\n";
	}
	cRuleset loaded;
	CHECK_NOTHROW(loaded = load_ruleset_for_game(dir));
	// Same as BoE, because the broken file contributed nothing.
	CHECK(loaded.spells().size() == builtin_ruleset().spells().size());
	CHECK(loaded.max_party == builtin_ruleset().max_party);
	CHECK(loaded.game == builtin_ruleset().game);
}

TEST_CASE("Every catalogue in the shipped BoE ruleset is non-empty and unique") {
	cRuleset over = load_overrides(boe_ruleset_path());
	auto ids_unique = [](auto& entries) {
		std::vector<int> ids;
		for(const auto& entry : entries) ids.push_back(entry.id);
		std::sort(ids.begin(), ids.end());
		return std::adjacent_find(ids.begin(), ids.end()) == ids.end();
	};
	CHECK(ids_unique(over.spells()));
	CHECK(ids_unique(over.item_types()));
	CHECK(ids_unique(over.item_abilities()));
	CHECK(ids_unique(over.monster_abilities()));
	// And nothing is left with the "unset" sentinel id.
	auto no_unset = [](auto& entries) {
		return std::all_of(entries.begin(), entries.end(), [](const auto& entry) { return entry.id >= 0; });
	};
	CHECK(no_unset(over.spells()));
	CHECK(no_unset(over.item_types()));
	CHECK(no_unset(over.item_abilities()));
	CHECK(no_unset(over.monster_abilities()));
}

TEST_CASE("The BoE ruleset's skills, traits and races match the string tables") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.skills().size() == 21);
	REQUIRE(over.traits().size() == 17);
	REQUIRE(over.races().size() == 22);
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");

	// The offsets the engine used to hardcode are now spelled out in the data:
	// skills name 2n+1 / description 2n+2; good traits 2n+1, bad traits
	// 22+2(n-10); races 35+2r.
	for(const RulesetSkill& entry : over.skills()) {
		CAPTURE(entry.id);
		if(entry.id > 18) {
			// MAX_HP / MAX_SP have no text, only a maximum.
			CHECK(entry.name.empty());
			CHECK(entry.max_level == (entry.id == 19 ? 250 : 150));
			continue;
		}
		CHECK(entry.name == get_str("skills", entry.id * 2 + 1));
		CHECK(entry.description == get_str("skills", entry.id * 2 + 2));
		// A few known BoE advancement numbers, so the data is not just self-consistent.
		// (These are the values the engine used to hardcode.)
		static const struct { eSkill skill; int cost, gold, max; } expected[] = {
			{eSkill::STRENGTH, 3, 50, 20},
			{eSkill::ARCHERY, 2, 50, 20},
			{eSkill::MAGE_SPELLS, 6, 250, 7},
			{eSkill::PRIEST_SPELLS, 5, 250, 7},
			{eSkill::ITEM_LORE, 4, 200, 10},
			{eSkill::LUCK, 5, 0, 20},
		};
		for(const auto& want : expected) {
			if(want.skill != static_cast<eSkill>(entry.id)) continue;
			CHECK(entry.cost == want.cost);
			CHECK(entry.gold_cost == want.gold);
			CHECK(entry.max_level == want.max);
		}
	}
	for(const RulesetTextEntry& entry : over.traits()) {
		CAPTURE(entry.id);
		int base = entry.id <= 9 ? entry.id * 2 + 1 : 21 + (entry.id - 10) * 2;
		CHECK(entry.name == get_str("traits", base));
		CHECK(entry.description == get_str("traits", base + 1));
	}
	for(const RulesetTextEntry& entry : over.races()) {
		CAPTURE(entry.id);
		CHECK(entry.name == get_str("traits", 35 + entry.id * 2));
		CHECK(entry.description == get_str("traits", 36 + entry.id * 2));
	}
	ResMgr::strings.popPath();
}

TEST_CASE("Skills, traits and races are named by the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK(skill_name(eSkill::STRENGTH) == "Strength");
	CHECK(skill_description(eSkill::STRENGTH).rfind("Measures how much brute", 0) == 0);
	CHECK(trait_name(eTrait::TOUGHNESS) == "Toughness");
	CHECK(trait_name(eTrait::FRAIL) == "Frail");
	CHECK(race_name(eRace::HUMAN) == "Human");
	CHECK(race_name(eRace::SLITH) == "Slithzerikai");

	cRuleset over;
	over.set_skills({{static_cast<int>(eSkill::STRENGTH), "Might", "How strong you are."}});
	over.set_traits({{static_cast<int>(eTrait::FRAIL), "Delicate", ""}});
	over.set_races({{static_cast<int>(eRace::HUMAN), "Earthling", ""}});
	set_scenario_ruleset(over);

	CHECK(skill_name(eSkill::STRENGTH) == "Might");
	CHECK(skill_description(eSkill::STRENGTH) == "How strong you are.");
	CHECK(trait_name(eTrait::FRAIL) == "Delicate");
	CHECK(race_name(eRace::HUMAN) == "Earthling");
	// Untouched entries keep the BoE text.
	CHECK(skill_name(eSkill::LUCK) == "Luck");
	CHECK(race_name(eRace::NEPHIL) == "Nephilim");

	set_scenario_ruleset(std::nullopt);
	CHECK(skill_name(eSkill::STRENGTH) == "Strength");
	CHECK(race_name(eRace::HUMAN) == "Human");
}

TEST_CASE("The BoE ruleset's alchemy recipes match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.alchemy().size() == cAlchemy::all_recipes().size());
	for(const RulesetAlchemy& recipe : over.alchemy()) {
		CAPTURE(recipe.id);
		const cAlchemy& engine = *eAlchemy(recipe.id);
		CHECK(recipe.value == engine.value);
		CHECK(recipe.difficulty == engine.difficulty);
		CHECK(recipe.ability == engine.ability);
		CHECK(recipe.abil_strength == engine.abil_strength);
		CHECK(recipe.abil_data == engine.abil_data.value);
		CHECK(recipe.ingred1 == engine.ingred1);
		CHECK(recipe.ingred2 == engine.ingred2);
		CHECK(recipe.use == engine.magic_use_type);
	}
}

TEST_CASE("Alchemy recipes come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	short original_value = (*eAlchemy::CURE_WEAK).value;
	CHECK(original_value == 40);

	cRuleset over;
	RulesetAlchemy recipe;
	recipe.id = static_cast<int>(eAlchemy::CURE_WEAK);
	recipe.value = 99;
	recipe.difficulty = 3;
	recipe.ability = eItemAbil::AFFECT_STATUS;
	recipe.abil_strength = 5;
	recipe.ingred1 = eItemAbil::HOLLY;
	recipe.ingred2 = eItemAbil::COMFREY;
	recipe.use = eItemUse::HELP_ONE;
	over.set_alchemy({recipe});
	set_scenario_ruleset(over);

	CHECK((*eAlchemy::CURE_WEAK).value == 99);
	CHECK((*eAlchemy::CURE_WEAK).difficulty == 3);
	CHECK((*eAlchemy::CURE_WEAK).ingred2 == eItemAbil::COMFREY);
	// Other recipes are untouched.
	CHECK((*eAlchemy::HEAL_WEAK).value == 60);

	set_scenario_ruleset(std::nullopt);
	CHECK((*eAlchemy::CURE_WEAK).value == original_value);
}

TEST_CASE("Skill advancement costs and maxima come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK(skill_point_cost(eSkill::MAGE_SPELLS) == 6);
	CHECK(skill_gold_cost(eSkill::MAGE_SPELLS) == 250);
	CHECK(skill_max_level(eSkill::MAGE_SPELLS) == 7);
	CHECK(skill_max_level(eSkill::MAX_HP) == 250);
	CHECK(skill_max_level(eSkill::MAX_SP) == 150);

	cRuleset over;
	over.set_skills({
		{static_cast<int>(eSkill::MAGE_SPELLS), "", "", 9, 400, 12},
		{static_cast<int>(eSkill::MAX_HP), "", "", 0, 0, 300},
	});
	set_scenario_ruleset(over);
	CHECK(skill_point_cost(eSkill::MAGE_SPELLS) == 9);
	CHECK(skill_gold_cost(eSkill::MAGE_SPELLS) == 400);
	CHECK(skill_max_level(eSkill::MAGE_SPELLS) == 12);
	CHECK(skill_max_level(eSkill::MAX_HP) == 300);
	// Unmentioned skills keep BoE values.
	CHECK(skill_point_cost(eSkill::STRENGTH) == 3);

	set_scenario_ruleset(std::nullopt);
	CHECK(skill_point_cost(eSkill::MAGE_SPELLS) == 6);
	CHECK(skill_max_level(eSkill::MAX_HP) == 250);
}

TEST_CASE("The BoE ruleset's level-indexed tables match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	CHECK(over.skill_bonus() == builtin_skill_bonus());
	CHECK(over.shop_cost_mult() == builtin_shop_cost_mult());
}

TEST_CASE("Level-indexed tables come from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	REQUIRE(skill_bonus.size() == 21);
	CHECK(skill_bonus[0] == -3);
	CHECK(skill_bonus[20] == 5);
	CHECK(shop_cost_mult == std::vector<short>({5,7,10,13,16,20,25}));

	cRuleset over;
	over.set_skill_bonus({0, 0, 0, 1, 1, 1, 2, 2, 2, 3});
	over.set_shop_cost_mult({1, 2, 3});
	set_scenario_ruleset(over);
	CHECK(skill_bonus.size() == 10);
	CHECK(skill_bonus[0] == 0);
	CHECK(shop_cost_mult.size() == 3);
	CHECK(shop_cost_mult[2] == 3);

	set_scenario_ruleset(std::nullopt);
	CHECK(skill_bonus.size() == 21);
	CHECK(skill_bonus[0] == -3);
	CHECK(shop_cost_mult.size() == 7);
}

TEST_CASE("The BoE ruleset's experience modifiers match the engine") {
	cRuleset over = load_overrides(boe_ruleset_path());
	CHECK(over.xp_base == 100);
	int mismatches = 0;
	for(const RulesetTextEntry& entry : over.traits()) {
		if(entry.xp_modifier != builtin_trait_xp_modifier(static_cast<eTrait>(entry.id))) mismatches++;
	}
	for(const RulesetTextEntry& entry : over.races()) {
		if(entry.xp_modifier != builtin_race_xp_modifier(static_cast<eRace>(entry.id))) mismatches++;
	}
	CHECK(mismatches == 0);
}

TEST_CASE("Experience per level comes from the ruleset") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	// A plain human with no traits needs the base amount.
	{
		cPlayer pc(no_party);
		pc.race = eRace::HUMAN;
		CHECK(pc.get_tnl() == 100);
	}
	// Race and trait modifiers apply: Nephil +12%, and the trait modifiers are
	// summed as a percentage.
	{
		cPlayer pc(no_party);
		pc.race = eRace::NEPHIL;
		CHECK(pc.get_tnl() == 112);
		pc.traits[eTrait::TOUGHNESS] = true;   // +10
		CHECK(pc.get_tnl() == 123);            // 112 * 1.10
	}

	// Changing the data changes advancement.
	cRuleset over;
	auto race = RulesetTextEntry{};
	race.id = static_cast<int>(eRace::NEPHIL);
	race.xp_modifier = 0;
	auto trait = RulesetTextEntry{};
	trait.id = static_cast<int>(eTrait::TOUGHNESS);
	trait.xp_modifier = 0;
	over.set_races({race});
	over.set_traits({trait});
	over.xp_base = 200;
	set_scenario_ruleset(over);
	{
		cPlayer pc(no_party);
		pc.race = eRace::NEPHIL;
		pc.traits[eTrait::TOUGHNESS] = true;
		// Both factors are percentages of the base, multiplied together:
		// 200 * 200 / 100 = 400.
		CHECK(pc.get_tnl() == 400);
	}

	set_scenario_ruleset(std::nullopt);
	CHECK(skill_name(eSkill::STRENGTH) == "Strength");
}

TEST_CASE("Character creation defaults come from the ruleset") {
	cRuleset over = load_overrides(boe_ruleset_path());
	CHECK(over.start_skill_points == 65);
	CHECK(over.start_hp == 6);
	CHECK(over.start_sp == 0);
	CHECK(over.start_exp_adj == 100);
	CHECK(over.prefab_skill_points == 60);
	CHECK(over.prefab_hp == 60);
	CHECK(over.prefab_sp == 90);
	CHECK(over.prefab_exp_adj == 50);

	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	{
		cPlayer pc(no_party);
		CHECK(pc.skill_pts == 65);
		CHECK(pc.max_health == 6);
		CHECK(pc.max_sp == 0);
		CHECK(pc.exp_adj == 100);
	}

	// A game that hands out more starting points changes what a new PC gets.
	cRuleset generous = current_ruleset();
	generous.start_skill_points = 90;
	generous.start_hp = 12;
	set_game_ruleset(generous);
	{
		cPlayer pc(no_party);
		CHECK(pc.skill_pts == 90);
		CHECK(pc.max_health == 12);
	}

	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	{
		cPlayer pc(no_party);
		CHECK(pc.skill_pts == 65);
	}
}

TEST_CASE("The shipped BoE ruleset covers every engine definition") {
	// This is the safety net that lets the code-built tables be deleted: if the
	// data ever loses an entry, everything that looks it up silently falls back to
	// engine defaults, so completeness has to be asserted explicitly.
	cRuleset over = load_overrides(boe_ruleset_path());

	// Every spell the engine's enum names, 0..61 and 100..161, plus the specials.
	CHECK(over.spells().size() == 147);
	// Every item type (0..27) and every ability with a known category.
	CHECK(over.item_types().size() == 28);
	for(const RulesetItemAbility& abil : over.item_abilities())
		CHECK(abil.category != eItemAbilCat::INVALID);
	// Every skill (0..20, including MAX_HP/MAX_SP), trait and race.
	CHECK(over.skills().size() == 21);
	CHECK(over.traits().size() == 17);
	CHECK(over.races().size() == 22);
	// Every monster ability the engine knows (1..23, 0 is NO_ABIL).
	CHECK(over.monster_abilities().size() == 23);
	// Every alchemy recipe.
	CHECK(over.alchemy().size() == cAlchemy::all_recipes().size());
	// And the level tables are the right lengths for their indices.
	CHECK(over.skill_bonus().size() == 21);
	CHECK(over.shop_cost_mult().size() == 7);
}

// A frozen fingerprint of the shipped BoE ruleset. This is the replacement for
// the code-built oracle: if the data changes without this constant changing too,
// the test fails, so an accidental edit to a cost, name or flag cannot slip by.
// When you change the data on purpose, update this value in the same commit.
static unsigned long long ruleset_fingerprint(const cRuleset& ruleset) {
	std::ostringstream out;
	{
		xml::Printer data("ruleset", out);
		ruleset.write_to(data);
	}
	// FNV-1a, 64-bit. No dependency needed and stable across platforms.
	unsigned long long hash = 1469598103934665603ull;
	for(unsigned char c : out.str()) {
		hash ^= c;
		hash *= 1099511628211ull;
	}
	return hash;
}

TEST_CASE("The shipped BoE ruleset matches its frozen fingerprint") {
	cRuleset over = load_overrides(boe_ruleset_path());
	unsigned long long hash = ruleset_fingerprint(over);
	CAPTURE(hash);
	CHECK(hash == 12317209540120882008ull);
}

TEST_CASE("Terrain abilities describe their flags as data") {
	cRuleset over = load_overrides(boe_ruleset_path());
	REQUIRE(over.terrain_abilities().size() == 24);

	// Change-when-step-on: a terrain picker on flag 1, a sound picker on flag 2.
	const RulesetTerrainAbility* step = over.find_terrain_ability(static_cast<int>(eTerSpec::CHANGE_WHEN_STEP_ON));
	REQUIRE(step != nullptr);
	CHECK(step->flags[0].picker == "terrain");
	CHECK(step->flags[0].max == "terrain-count");
	CHECK(step->flags[0].label == "Terrain to change to");
	CHECK(step->flags[1].picker == "sound");
	CHECK(step->flags[2].picker.empty());

	// Damaging: numeric ranges on flags 1-2, a damage-type picker on flag 3.
	const RulesetTerrainAbility* damaging = over.find_terrain_ability(static_cast<int>(eTerSpec::DAMAGING));
	REQUIRE(damaging != nullptr);
	CHECK(damaging->flags[0].max == "100");
	CHECK(damaging->flags[1].max == "100");
	CHECK(damaging->flags[2].picker == "damage");
	CHECK(damaging->flags[2].max == "8");

	// Dangerous allows a negative strength.
	const RulesetTerrainAbility* dangerous = over.find_terrain_ability(static_cast<int>(eTerSpec::DANGEROUS));
	REQUIRE(dangerous != nullptr);
	CHECK(dangerous->flags[0].min == -8);
	CHECK(dangerous->flags[0].max == "8");
	CHECK(dangerous->flags[2].picker == "status");

	// Call special exposes the icon picker on flag 3 and the special-node button.
	const RulesetTerrainAbility* call = over.find_terrain_ability(static_cast<int>(eTerSpec::CALL_SPECIAL));
	REQUIRE(call != nullptr);
	CHECK(call->edits_special);
	CHECK(call->flags[0].max == "special-count");
	CHECK(call->flags[2].picker == "tiny-icon");

	// Abilities with nothing to configure declare no pickers at all.
	const RulesetTerrainAbility* bridge = over.find_terrain_ability(static_cast<int>(eTerSpec::BRIDGE));
	REQUIRE(bridge != nullptr);
	for(const RulesetTerrainFlag& flag : bridge->flags) CHECK(flag.picker.empty());
}

TEST_CASE("A scenario can override terrain ability behaviour") {
	set_game_ruleset(load_ruleset_for_game(fs::current_path()/".."/"rsrc"/"games"/"boe"));
	CHECK(current_ruleset().find_terrain_ability(static_cast<int>(eTerSpec::DAMAGING))->flags[2].max == "8");

	cRuleset over;
	RulesetTerrainAbility damaging;
	damaging.id = static_cast<int>(eTerSpec::DAMAGING);
	damaging.flags[0] = {"", 0, "50", "Sides per die"};
	damaging.flags[1] = {"", 0, "50", "Number of sides"};
	damaging.flags[2] = {"damage", 0, "4", "Damage type"};
	over.set_terrain_abilities({damaging});
	set_scenario_ruleset(over);

	const RulesetTerrainAbility* rule = current_ruleset().find_terrain_ability(static_cast<int>(eTerSpec::DAMAGING));
	REQUIRE(rule != nullptr);
	CHECK(rule->flags[0].max == "50");
	CHECK(rule->flags[2].max == "4");
	// Abilities the overlay did not mention keep BoE's rules.
	CHECK(current_ruleset().find_terrain_ability(static_cast<int>(eTerSpec::CONVEYOR))->flags[0].picker == "direction");

	set_scenario_ruleset(std::nullopt);
	CHECK(current_ruleset().find_terrain_ability(static_cast<int>(eTerSpec::DAMAGING))->flags[0].max == "100");
}
