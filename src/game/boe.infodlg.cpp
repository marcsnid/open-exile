
#include <cstdio>
#include <map>

#include "boe.global.hpp"
#include "scenario/rules_text.hpp"

#include "universe/universe.hpp"

#include "boe.graphics.hpp"
#include "boe.newgraph.hpp"
#include "boe.items.hpp"
#include <cstring>
#include "boe.monster.hpp"
#include "boe.party.hpp"
#include "boe.locutils.hpp"
#include "boe.text.hpp"
#include "sounds.hpp"
#include "boe.infodlg.hpp"
#include "boe.fileio.hpp"
#include "boe.main.hpp"
#include "mathutil.hpp"
#include "dialogxml/dialogs/strdlog.hpp"
#include "dialogxml/dialogs/dialog_host.hpp"
#include "dialogxml/modern/modern.hpp"
#include "dialogxml/widgets/button.hpp"
#include "dialogxml/widgets/led.hpp"
#include "fileio/fileio.hpp"
#include "fileio/resmgr/res_dialog.hpp"
#include "tools/stringutil.hpp"
#include "tools/prefs.hpp"
#include "spell.hpp"
#include "view_dialogs.hpp"
#include "tools/cursors.hpp"
#include "utility.hpp"
#include "replay.hpp"
#include <fmt/format.h>

short mage_spell_pos = 0,priest_spell_pos = 0,skill_pos = 0;

extern std::map<eSkill,short> skill_cost;
extern std::map<eSkill,short> skill_max;
extern std::map<eSkill,short> skill_g_cost;
extern short cur_town_talk_loaded;
extern short on_monst_menu[256];

bool full_roster = false;

extern short dest_personalities[40];
extern location dest_locs[40];

extern short dest_personalities[40];
location source_locs[6] = {loc(2,9),loc(0,6),loc(3,6),loc(3,4),loc(6,2),loc(0,0)};
extern location dest_locs[40] ;
extern char *alch_names[];
extern cUniverse univ;
extern eGameMode overall_mode;

// Displaying string vars
short store_str1a;
short store_str1b;
short store_str2a;

static void display_pc_info(cDialog& me, const short pc_num);

namespace {

static std::string ctrl_text(cDialog& dlg, const std::string& id) {
	if(!dlg.hasControl(id)) return "";
	return dlg[id].getText();
}

static bool ctrl_led(cDialog& dlg, const std::string& id) {
	if(!dlg.hasControl(id)) return false;
	auto* led = dynamic_cast<cLed*>(&dlg[id]);
	return led && led->getState() != led_off;
}

static void add_stat(moddlg::cSpec& spec, const char* label, const std::string& value) {
	if(!value.empty()) spec.stats.push_back({label, value});
}

static moddlg::cBtn nav_button(const std::string& id, const std::string& label) {
	moddlg::cBtn btn;
	btn.id = id;
	btn.label = label;
	btn.role = moddlg::BTN_NEUTRAL;
	return btn;
}

static moddlg::cBtn ok_button(const std::string& id, const std::string& label) {
	moddlg::cBtn btn;
	btn.id = id;
	btn.label = label;
	btn.role = moddlg::BTN_OK;
	return btn;
}

static moddlg::cBtn cancel_button(const std::string& id, const std::string& label) {
	moddlg::cBtn btn;
	btn.id = id;
	btn.label = label;
	btn.role = moddlg::BTN_CANCEL;
	return btn;
}

/// Add a portrait chip row for every living party member. Clicking a chip
/// switches the information dialog to that character.
static void add_party_chips(moddlg::cSpec& spec, short selected) {
	moddlg::cChipRow row;
	row.label = "Party:";
	row.height = 40;
	for(size_t i = 0; i < univ.party.size(); i++) {
		const cPlayer& who = univ.party[i];
		moddlg::cChip chip;
		chip.id = "pc" + std::to_string(i);
		chip.pic = who.which_graphic;
		chip.active = static_cast<short>(i) == selected;
		chip.enabled = who.main_status == eMainStatus::ALIVE;
		// Level is already in the sheet; keep the chips to portraits only,
		// except for a useful status when a member cannot be selected.
		if(who.main_status == eMainStatus::ABSENT) chip.value = "Away";
		else if(!chip.enabled) chip.value = "Dead";
		chip.danger = !chip.enabled;
		row.chips.push_back(std::move(chip));
	}
	if(!row.chips.empty()) spec.chip_rows.push_back(std::move(row));
}

static bool pc_alive_at(size_t i) {
	return i < univ.party.size() && univ.party[i].main_status == eMainStatus::ALIVE;
}

static void step_pc(short& pc_num, int direction) {
	if(univ.party.size() == 0) return;
	int size = static_cast<int>(univ.party.size());
	for(int step = 1; step <= size; step++) {
		int next = (static_cast<int>(pc_num) + direction * step) % size;
		if(next < 0) next += size;
		if(pc_alive_at(static_cast<size_t>(next))) {
			pc_num = static_cast<short>(next);
			return;
		}
	}
}

static void show_pc_info_modern(short pc_num) {
	moddlg::cSpec spec;
	spec.id = "pc-info";
	spec.title = "Character Info";
	spec.list = false;
	// A character sheet has a lot of information; use the room the screen has
	// instead of squeezing it into the gap left by the HUD.
	spec.fullscreen = true;

	auto refresh = [&spec, &pc_num]() {
		spec.stats.clear();
		spec.paragraphs.clear();
		spec.chip_rows.clear();
		if(pc_num < 0 || pc_num >= static_cast<short>(univ.party.size())) return;

		cDialog dlg(*ResMgr::dialogs.get("pc-info"));
		for(short i = 0; i < 19; i++) {
			std::string lbl = "lbl" + util::lexical_cast<std::string>(i + 1);
			dlg[lbl].setText(skill_name(eSkill(i)));
		}
		display_pc_info(dlg, pc_num);

		if(dlg.hasControl("pic")) {
			auto& pict = dynamic_cast<cPict&>(dlg["pic"]);
			if(pict.getPicType() != PIC_NONE) {
				spec.pic.valid = true;
				spec.pic.num = pict.getPicNum();
				spec.pic.type = static_cast<short>(pict.getPicType());
			}
		}

		if(!ctrl_text(dlg, "weight").empty())
			spec.paragraphs.push_back(ctrl_text(dlg, "weight"));
		add_stat(spec, "Name", ctrl_text(dlg, "name"));
		add_stat(spec, "Level", ctrl_text(dlg, "lvl"));
		add_stat(spec, "Experience", ctrl_text(dlg, "xp"));
		add_stat(spec, "Next level", ctrl_text(dlg, "progress"));
		add_stat(spec, "Skill points", ctrl_text(dlg, "skp"));
		add_stat(spec, "Health", ctrl_text(dlg, "hp"));
		add_stat(spec, "Spell points", ctrl_text(dlg, "sp"));
		add_stat(spec, "Encumbrance", ctrl_text(dlg, "encumb"));
		// These are the control names used by pc-info.xml; the numeric skill
		// index is not a control id. Using the wrong ids made every skill row
		// disappear from the modern sheet.
		static const char* stat_ids[] = {
			"str", "dex", "int", "edged", "bashing", "pole", "thrown",
			"archery", "defense", "mage", "priest", "mage-lore", "alchemy",
			"item-lore", "traps", "lockpick", "assassin", "poison", "luck",
		};
		for(short i = 0; i < 19; i++) {
			add_stat(spec, skill_name(eSkill(i)).c_str(), ctrl_text(dlg, stat_ids[i]));
		}
		std::string w1 = ctrl_text(dlg, "weap1a");
		std::string w1b = ctrl_text(dlg, "weap1b");
		if(!w1b.empty()) w1 += " - " + w1b;
		add_stat(spec, "Weapon 1", w1);
		std::string w2 = ctrl_text(dlg, "weap2a");
		std::string w2b = ctrl_text(dlg, "weap2b");
		if(!w2b.empty()) w2 += " - " + w2b;
		add_stat(spec, "Weapon 2", w2);

		// Advantages and disadvantages belong on the sheet itself; there is
		// no reason to send the player through the old editor-style dialog.
		const cPlayer& pc = univ.party[pc_num];
		add_stat(spec, "Race", race_name(pc.race));
		std::vector<std::string> advantages, disadvantages;
		std::vector<std::pair<std::string, std::string>> trait_details;
		for(int i = 0; i <= static_cast<int>(eTrait::ANAMA); i++) {
			eTrait trait = static_cast<eTrait>(i);
			if(!pc.traits[trait]) continue;
			std::string name = trait_name(trait);
			if(name.empty()) name = "Trait " + std::to_string(i + 1);
			std::string detail = trait_description(trait);
			for(char& c : detail) {
				if(c == '|') c = ' ';
			}
			if(!detail.empty())
				trait_details.push_back({name, detail});
			if(i < 10) advantages.push_back(name);
			else disadvantages.push_back(name);
		}
		auto join_names = [](const std::vector<std::string>& names) {
			std::string out;
			for(size_t i = 0; i < names.size(); i++) {
				if(i > 0) out += ", ";
				out += names[i];
			}
			return out;
		};
		add_stat(spec, "Advantages", advantages.empty() ? "None" : join_names(advantages));
		add_stat(spec, "Disadvantages", disadvantages.empty() ? "None" : join_names(disadvantages));
		// Spell out what each active trait actually does; names alone don't
		// tell the player what their character is.
		for(const auto& detail : trait_details)
			add_stat(spec, detail.first.c_str(), detail.second);

		add_party_chips(spec, pc_num);
	};
	refresh();

	spec.buttons = {
		nav_button("seealch", "Alchemy"),
		ok_button("done", "Done"),
	};
	spec.default_btn = "done";
	spec.escape_btn = "done";
	spec.on_chip = [&spec, &pc_num, refresh](moddlg::cSpec&, const std::string& id) {
		if(id.rfind("pc", 0) != 0) return;
		short which = static_cast<short>(std::atoi(id.substr(2).c_str()));
		if(!pc_alive_at(static_cast<size_t>(which))) return;
		pc_num = which;
		refresh();
	};
	spec.on_button = [&pc_num, refresh](moddlg::cSpec&, const std::string& id, long) {
		if(id == "seealch") { display_alchemy(); return true; }
		return false;
	};
	spec.on_alias = [&pc_num, refresh](moddlg::cSpec&, const std::string& id, long) -> bool {
		if(id == "left" || id == "right") {
			step_pc(pc_num, id == "left" ? -1 : 1);
			refresh();
			return true;
		}
		return false;
	};
	moddlg::show(spec);
}

enum class eJournalSection { ENCOUNTERS, CONVERSATIONS, EVENTS, NOTES };

static std::string journal_section_name(eJournalSection section) {
	switch(section) {
		case eJournalSection::ENCOUNTERS: return "Encounter Notes";
		case eJournalSection::CONVERSATIONS: return "Conversation Journal";
		case eJournalSection::EVENTS: return "Journal of Travels";
		case eJournalSection::NOTES: return "Notes";
	}
	return "Journal";
}

static size_t journal_count(eJournalSection section) {
	switch(section) {
		case eJournalSection::ENCOUNTERS: return univ.party.special_notes.size();
		case eJournalSection::CONVERSATIONS: return univ.party.talk_save.size();
		case eJournalSection::EVENTS: return univ.party.journal.size();
		case eJournalSection::NOTES: return 0;
	}
	return 0;
}

static void delete_journal_entry(eJournalSection section, size_t index) {
	if(index >= journal_count(section)) return;
	switch(section) {
		case eJournalSection::ENCOUNTERS:
			univ.party.special_notes.erase(univ.party.special_notes.begin() + index);
			break;
		case eJournalSection::CONVERSATIONS:
			univ.party.talk_save.erase(univ.party.talk_save.begin() + index);
			break;
		case eJournalSection::EVENTS:
			break; // The event journal is not deletable.
		case eJournalSection::NOTES:
			break; // Notes are edited in place, not deleted as entries.
	}
}

/// One consolidated journal interface for encounter notes, conversation
/// notes and the event journal. The section chips replace three separate
/// legacy dialogs.
static void show_journal_modern(eJournalSection initial) {
	struct journal_state {
		eJournalSection section;
		size_t index = 0;
		size_t alias_page = 0;
	} st{initial, 0, 0};

	moddlg::cSpec spec;
	spec.id = "journal";
	spec.title = "Journal";
	spec.list = false;
	spec.large = true;

	auto refresh = [&spec, &st]() {
		spec.paragraphs.clear();
		spec.buttons.clear();
		spec.inputs.clear();
		spec.pic = {8, static_cast<short>(PIC_DLOG), true};
		size_t count = journal_count(st.section);
		if(count > 0 && st.index >= count) st.index = count - 1;
		if(count == 0) st.index = 0;

		spec.title = journal_section_name(st.section);
		if(st.section == eJournalSection::NOTES) {
			spec.paragraphs.push_back("Write anything you want to remember here. These notes are saved with your party.");
			spec.inputs.push_back({"journal-notes", "", univ.party.journal_notes,
				false, 16384, false, true});
		} else if(count == 0) {
			spec.paragraphs.push_back("Nothing recorded here yet.");
		} else {
			spec.paragraphs.push_back(fmt::format("Entry {} of {}.", st.index + 1, count));
			switch(st.section) {
				case eJournalSection::ENCOUNTERS: {
					const auto& note = univ.party.special_notes[st.index];
					spec.paragraphs.push_back(note.the_str);
					if(!note.where.empty()) spec.paragraphs.push_back("Where: " + note.where);
					break;
				}
				case eJournalSection::CONVERSATIONS: {
					const auto& talk = univ.party.talk_save[st.index];
					if(!talk.who_said.empty()) spec.paragraphs.push_back("Speaking with: " + talk.who_said);
					if(!talk.in_town.empty()) spec.paragraphs.push_back("Located in: " + talk.in_town);
					if(!talk.the_str1.empty()) spec.paragraphs.push_back(talk.the_str1);
					if(!talk.the_str2.empty()) spec.paragraphs.push_back(talk.the_str2);
					break;
				}
				case eJournalSection::EVENTS: {
					const auto& entry = univ.party.journal[st.index];
					spec.paragraphs.push_back(fmt::format("Day {}", entry.day));
					spec.paragraphs.push_back(entry.the_str);
					spec.pic = {24, static_cast<short>(PIC_DLOG), true};
					break;
				}
				case eJournalSection::NOTES:
					break;
			}
		}

		if(st.section != eJournalSection::NOTES && count > 1) {
			spec.buttons.push_back(nav_button("left", "Previous"));
			spec.buttons.push_back(nav_button("right", "Next"));
		}
		if(st.section != eJournalSection::EVENTS && st.section != eJournalSection::NOTES && count > 0)
			spec.buttons.push_back(cancel_button("del", "Delete"));
		spec.buttons.push_back(ok_button("done", "Done"));

		spec.chip_rows.clear();
		moddlg::cChipRow row;
		row.label = "Section:";
		for(auto section : {eJournalSection::ENCOUNTERS, eJournalSection::CONVERSATIONS,
			eJournalSection::EVENTS, eJournalSection::NOTES}) {
			moddlg::cChip chip;
			switch(section) {
				case eJournalSection::ENCOUNTERS: chip.id = "sec-encounters"; break;
				case eJournalSection::CONVERSATIONS: chip.id = "sec-conversations"; break;
				case eJournalSection::EVENTS: chip.id = "sec-events"; break;
				case eJournalSection::NOTES: chip.id = "sec-notes"; break;
			}
			chip.label = journal_section_name(section);
			chip.active = section == st.section;
			if(section != eJournalSection::NOTES)
				chip.value = std::to_string(journal_count(section));
			row.chips.push_back(std::move(chip));
		}
		spec.chip_rows.push_back(std::move(row));
	};
	refresh();

	spec.default_btn = "done";
	spec.escape_btn = "done";
	spec.on_input = [](moddlg::cSpec&, const std::string& id, const std::string& value) {
		if(id == "journal-notes") univ.party.journal_notes = value;
	};
	spec.on_chip = [&spec, &st, refresh](moddlg::cSpec&, const std::string& id) {
		if(id == "sec-encounters") st.section = eJournalSection::ENCOUNTERS;
		else if(id == "sec-conversations") st.section = eJournalSection::CONVERSATIONS;
		else if(id == "sec-events") st.section = eJournalSection::EVENTS;
		else if(id == "sec-notes") st.section = eJournalSection::NOTES;
		else return;
		st.index = 0;
		st.alias_page = 0;
		refresh();
	};
	spec.on_button = [&spec, &st, refresh](moddlg::cSpec&, const std::string& id, long) {
		size_t count = journal_count(st.section);
		if(id == "left" && count > 0) {
			st.index = (st.index == 0) ? count - 1 : st.index - 1;
			refresh();
			return true;
		}
		if(id == "right" && count > 0) {
			st.index = (st.index + 1) % count;
			refresh();
			return true;
		}
		if(id == "del" && count > 0) {
			delete_journal_entry(st.section, st.index);
			refresh();
			return true;
		}
		return false;
	};
	spec.on_alias = [&spec, &st, refresh](moddlg::cSpec&, const std::string& id, long) -> bool {
		size_t count = journal_count(st.section);
		if(id == "left" && count > 0) {
			st.alias_page = (st.alias_page == 0) ? count - 1 : st.alias_page - 1;
			st.index = st.alias_page;
			refresh();
			return true;
		}
		if(id == "right" && count > 0) {
			st.alias_page = (st.alias_page + 1) % count;
			st.index = st.alias_page;
			refresh();
			return true;
		}
		if(id == "del" || id == "del1" || id == "del2" || id == "del3") {
			if(st.section == eJournalSection::EVENTS) return true;
			size_t which = st.alias_page;
			if(id.size() == 4) which = st.alias_page * 3 + (id[3] - '1');
			if(which < count) {
				delete_journal_entry(st.section, which);
				if(which >= journal_count(st.section) && which > 0) which--;
				st.alias_page = which;
				st.index = which;
				refresh();
			}
			return true;
		}
		return false;
	};
	moddlg::show(spec);
}

} // namespace

short store_str2b;
short store_page_on,store_num_i;

// Misc dialog vars
short position;
long num_entries;
unsigned short cur_entry;

static void put_spell_info(cDialog& me, eSkill display_mode) {
	std::ostringstream store_text;
	short pos,ran;
	std::string res;
	
	pos = display_mode == eSkill::MAGE_SPELLS ? mage_spell_pos : priest_spell_pos;
	res = display_mode == eSkill::MAGE_SPELLS ? "mage-spells" : "priest-spells";
	eSpell spell = cSpell::fromNum(display_mode, pos);
	ran = (*spell).range;
	
	// Names come from the ruleset now (they can be renamed per game); this used
	// to read the shared string table directly, which bypassed any override.
	me["name"].setText((*spell).name());
	
	if((*spell).cost >= 0)
		store_text << (*spell).level << "/" << (*spell).cost;
	else store_text << (*spell).level << "/?";
	me["cost"].setText(store_text.str());
	
	if(ran == 0) {
		me["range"].setText("");
	}
	else me["range"].setTextToNum(ran);
	
	me["desc"].setText(get_str(res, pos + 1));
	// Spells that require resurrection balm need to adapt their description based on whether the scenario supports it.
	if(spell == eSpell::RAISE_DEAD || spell == eSpell::RESURRECT){
		if(!univ.party.scen_name.empty() && univ.scenario.has_feature_flag("resurrection-balm")){
			// Balm supported, so remove the markup around the balm part of the description
			me["desc"].replaceText("<", "");
			me["desc"].replaceText(">", "");
		}else{
			// Scenario doesn't support balm, so erase it from the description.
			size_t start_balm_message = me["desc"].getText().find("<");
			size_t end_balm_message = me["desc"].getText().find(">") + 1;
			std::string balm_message = me["desc"].getText().substr(start_balm_message, end_balm_message - start_balm_message);
			me["desc"].replaceText(balm_message, "");
		}
	}

	me["when"].setText(get_str("spell-times", (*spell).when_cast));
}


static bool display_spells_event_filter(cDialog& me, std::string item_hit, eSkill display_mode) {
	short store;
	if(item_hit == "done") {
		me.toast(true);
	} else {
		store = display_mode == eSkill::MAGE_SPELLS ? mage_spell_pos : priest_spell_pos;
		if(item_hit == "left") {
			int slots = display_mode == eSkill::MAGE_SPELLS ? cSpell::mage_slots() : cSpell::priest_slots();
			store = (store == 0) ? slots - 1 : store - 1;
		}
		else {
			int slots = display_mode == eSkill::MAGE_SPELLS ? cSpell::mage_slots() : cSpell::priest_slots();
			store = (store + 1) % slots;
		}
		if(display_mode == eSkill::MAGE_SPELLS)
			mage_spell_pos = store;
		else priest_spell_pos = store;
		put_spell_info(me, display_mode);
	}
	return true;
}
//short force_spell; // if 100, ignore
void display_spells(eSkill mode,short force_spell,cDialog* parent, bool record) {
	if(recording && record){
		std::map<std::string,std::string> info;
		info["mode"] = util::lexical_cast<std::string>(mode);
		info["force_spell"] = util::lexical_cast<std::string>(force_spell);
		record_action("display_spells", info);
	}
	using namespace std::placeholders;
	if(force_spell < 100) {
		if(mode == eSkill::MAGE_SPELLS)
			mage_spell_pos = force_spell;
		else priest_spell_pos = force_spell;
	}
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "spell-info";
		spec.title = "Spell Info";
		spec.pic = {static_cast<short>(mode == eSkill::MAGE_SPELLS ? 14 : 15),
			static_cast<short>(PIC_DLOG), true};
		spec.list = false;
		auto refresh = [&spec, mode]() {
			spec.stats.clear();
			spec.paragraphs.clear();
			cDialog dlg(*ResMgr::dialogs.get("spell-info"));
			put_spell_info(dlg, mode);
			dlg["type"].setText(mode == eSkill::MAGE_SPELLS ? "Mage Spells" : "Priest Spells");
			add_stat(spec, "Type", ctrl_text(dlg, "type"));
			add_stat(spec, "Name", ctrl_text(dlg, "name"));
			add_stat(spec, "Level / Cost", ctrl_text(dlg, "cost"));
			add_stat(spec, "Range", ctrl_text(dlg, "range"));
			add_stat(spec, "When", ctrl_text(dlg, "when"));
			std::string desc = ctrl_text(dlg, "desc");
			if(!desc.empty()) spec.paragraphs.push_back(desc);
		};
		refresh();
		moddlg::cBtn left;
		left.id = "left";
		left.label = "Previous";
		left.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn right;
		right.id = "right";
		right.label = "Next";
		right.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn done;
		done.id = "done";
		done.label = "Done";
		done.role = moddlg::BTN_OK;
		spec.buttons = {left, right, done};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_button = [mode, refresh](moddlg::cSpec&, const std::string& id, long) {
			if(id != "left" && id != "right") return false;
			short& pos = (mode == eSkill::MAGE_SPELLS) ? mage_spell_pos : priest_spell_pos;
			int slots = mode == eSkill::MAGE_SPELLS ? cSpell::mage_slots() : cSpell::priest_slots();
			if(id == "left") pos = (pos == 0) ? slots - 1 : pos - 1;
			else pos = (pos + 1) % slots;
			refresh();
			return true;
		};
		moddlg::show(spec);
		return;
	}
	
	cDialog spellInfo(*ResMgr::dialogs.get("spell-info"), parent);
	spellInfo.attachClickHandlers(std::bind(display_spells_event_filter,_1,_2,mode), {"done","left","right"});
	
	dynamic_cast<cPict&>(spellInfo["icon"]).setPict(mode == eSkill::MAGE_SPELLS ? 14 : 15);
	put_spell_info(spellInfo, mode);
	if(mode == eSkill::MAGE_SPELLS)
		spellInfo["type"].setText("Mage Spells");
	else spellInfo["type"].setText("Priest Spells");
	
	spellInfo.run();
}

static void put_skill_info(cDialog& me) {
	std::string store_text;
	eSkill pos;
	
	pos = eSkill(skill_pos);
	
	store_text = skill_name(eSkill(skill_pos));
	me["name"].setText(store_text.c_str());
	me["skp"].setTextToNum(skill_point_cost(pos));
	me["gold"].setTextToNum(skill_gold_cost(pos));
	me["max"].setTextToNum(skill_max_level(pos));
	
	store_text = skill_description(eSkill(skill_pos));
	me["desc"].setText(store_text);
	store_text = get_str("tips", 1 + skill_pos);
	me["tips"].setText(store_text);
}


static bool display_skills_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	if(item_hit == "done") {
		me.toast(true);
	} else {
		if(item_hit == "left") {
			skill_pos = (skill_pos == 0) ? 18 : skill_pos - 1;
		}
		else {
			skill_pos = (skill_pos + 1) % 19;
		}
		put_skill_info(me);
	}
	return true;
}

void display_skills(eSkill force_skill,cDialog* parent, bool record) {
	if(recording && record){
		record_action("display_skills", util::lexical_cast<std::string>(force_skill));
	}
	if(force_skill != eSkill::INVALID)
		skill_pos = int(force_skill);
	if(skill_pos < 0)
		skill_pos = 0;
	if(skill_pos > 18)
		skill_pos = 18;
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "skill-info";
		spec.title = "Skill Info";
		spec.pic = {24, static_cast<short>(PIC_DLOG), true};
		spec.list = false;
		auto refresh = [&spec]() {
			spec.stats.clear();
			spec.paragraphs.clear();
			cDialog dlg(*ResMgr::dialogs.get("skill-info"));
			put_skill_info(dlg);
			add_stat(spec, "Name", ctrl_text(dlg, "name"));
			add_stat(spec, "Skill Pts.", ctrl_text(dlg, "skp"));
			add_stat(spec, "Gold", ctrl_text(dlg, "gold"));
			add_stat(spec, "Max Level", ctrl_text(dlg, "max"));
			std::string desc = ctrl_text(dlg, "desc");
			std::string tips = ctrl_text(dlg, "tips");
			if(!desc.empty()) spec.paragraphs.push_back(desc);
			if(!tips.empty()) spec.paragraphs.push_back("Tips: " + tips);
		};
		refresh();
		moddlg::cBtn left;
		left.id = "left";
		left.label = "Previous";
		left.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn right;
		right.id = "right";
		right.label = "Next";
		right.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn done;
		done.id = "done";
		done.label = "Done";
		done.role = moddlg::BTN_OK;
		spec.buttons = {left, right, done};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_button = [refresh](moddlg::cSpec&, const std::string& id, long) {
			if(id != "left" && id != "right") return false;
			if(id == "left") skill_pos = (skill_pos == 0) ? 18 : skill_pos - 1;
			else skill_pos = (skill_pos + 1) % 19;
			refresh();
			return true;
		};
		moddlg::show(spec);
		return;
	}
	
	cDialog skillDlog(*ResMgr::dialogs.get("skill-info"), parent);
	skillDlog.attachClickHandlers(display_skills_event_filter,{"done", "left", "right"});
	
	put_skill_info(skillDlog);
	
	skillDlog.run();
}

static bool display_pc_item_event_filter(cDialog& me, std::string item_hit, cItem& store_i, short& item, const short pc_num) {
	
	if(item_hit == "done") {
		me.toast(true);
	} else if(item_hit == "left") {
		do {
			item = (item == 0) ? 23 : item - 1;
		} while(univ.party[pc_num].items[item].variety == eItemType::NO_ITEM);
		store_i = univ.party[pc_num].items[item];
		put_item_info(me,store_i,univ.scenario);
	} else if(item_hit == "right") {
		do {
			item = (item == 23) ? 0 : item + 1;
		} while(univ.party[pc_num].items[item].variety == eItemType::NO_ITEM);
		store_i = univ.party[pc_num].items[item];
		put_item_info(me,store_i,univ.scenario);
	}
	return true;
}

void display_pc_item(short pc_num,short item,cItem si,cDialog* parent) {
	using namespace std::placeholders;
	cItem store_i;
	if(!window_is_pc(eItemWinMode(pc_num)))
		store_i = si;
	else store_i = univ.party[pc_num].items[item];
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		bool navigable = window_is_pc(eItemWinMode(pc_num));
		moddlg::cSpec spec;
		spec.id = "item-info";
		spec.title = "Item Info";
		spec.list = false;
		cDialog dlg(*ResMgr::dialogs.get("item-info"));
		auto refresh = [&spec, &dlg, &store_i]() {
			spec.stats.clear();
			spec.paragraphs.clear();
			spec.toggles.clear();
			put_item_info(dlg, store_i, univ.scenario);
			add_stat(spec, "Name", ctrl_text(dlg, "name"));
			add_stat(spec, "Type", ctrl_text(dlg, "type"));
			add_stat(spec, "Value", ctrl_text(dlg, "val"));
			add_stat(spec, "Damage", ctrl_text(dlg, "dmg"));
			add_stat(spec, "Bonus", ctrl_text(dlg, "bonus"));
			add_stat(spec, "Defend", ctrl_text(dlg, "def"));
			add_stat(spec, "Encumbrance", ctrl_text(dlg, "enc"));
			add_stat(spec, "Uses", ctrl_text(dlg, "use"));
			add_stat(spec, "Item Level", ctrl_text(dlg, "lvl"));
			add_stat(spec, "Weight", ctrl_text(dlg, "weight"));
			add_stat(spec, "Ability", ctrl_text(dlg, "abil"));
			std::string desc = ctrl_text(dlg, "desc");
			if(!desc.empty()) spec.paragraphs.push_back(desc);
			if(dlg.hasControl("magic"))
				spec.toggles.push_back({"magic", "Magic?", ctrl_led(dlg, "magic"), false});
			if(dlg.hasControl("id"))
				spec.toggles.push_back({"id", "Identified?", ctrl_led(dlg, "id"), false});
			if(store_i.graphic_num >= 1000)
				spec.pic = {static_cast<short>(store_i.graphic_num - 1000),
					static_cast<short>(PIC_CUSTOM_ITEM), true};
			else spec.pic = {static_cast<short>(store_i.graphic_num),
				static_cast<short>(PIC_ITEM), true};
		};
		refresh();
		moddlg::cBtn left;
		left.id = "left";
		left.label = "Previous";
		left.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn right;
		right.id = "right";
		right.label = "Next";
		right.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn done;
		done.id = "done";
		done.label = "Done";
		done.role = moddlg::BTN_OK;
		if(navigable) spec.buttons = {left, right, done};
		else spec.buttons = {done};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_alias = [](moddlg::cSpec&, const std::string& id, long) {
			return id == "id" || id == "magic";
		};
		spec.on_button = [navigable, pc_num, &item, &store_i, refresh](moddlg::cSpec&, const std::string& id, long) {
			if(!navigable || (id != "left" && id != "right")) return false;
			if(id == "left") {
				do { item = (item == 0) ? 23 : item - 1; }
				while(univ.party[pc_num].items[item].variety == eItemType::NO_ITEM);
			} else {
				do { item = (item == 23) ? 0 : item + 1; }
				while(univ.party[pc_num].items[item].variety == eItemType::NO_ITEM);
			}
			store_i = univ.party[pc_num].items[item];
			refresh();
			return true;
		};
		moddlg::show(spec);
		return;
	}
	
	cDialog itemInfo(*ResMgr::dialogs.get("item-info"),parent);
	// By attaching the click handler to "id" and "magic", we suppress normal LED behaviour
	itemInfo.attachClickHandlers(std::bind(display_pc_item_event_filter, _1, _2, std::ref(store_i), std::ref(item), pc_num), {"done","left","right","id","magic"});
	
	if(!window_is_pc(eItemWinMode(pc_num))) {
		itemInfo["left"].hide();
		itemInfo["right"].hide();
	}
	
	put_item_info(itemInfo,si,univ.scenario);
	
	itemInfo.run();
}

static bool display_monst_event_filter(cDialog& me, std::string item_hit, cCreature& store_m) {
	// This is a bit hacky; keep a cPopulation here to handle the full roster; it's treated like a rotating buffer.
	static cPopulation roster;
	roster.init(60);
	
	if(item_hit == "left") {
		if(position == 0) {
			for(short i = 255; on_monst_menu[i] < 0 && i > 0; i--)
				position = i;
		}
		else position--;
		
		if(on_monst_menu[position] < 0)
			position = 0;
	} else if(item_hit == "right") {
		position++;
		if(on_monst_menu[position] < 0)
			position = 0;
	} else if(item_hit != "none")
		return true; // Means an immunity LED was hit
	
	if(roster[position % 60].number != on_monst_menu[position]) {
		cMonster& monst = univ.scenario.scen_monsters[on_monst_menu[position]];
		roster.assign(position % 60, cCreature(on_monst_menu[position]), monst, univ.party.easy_mode, univ.difficulty_adjust());
	}
	store_m = roster[position % 60];
	put_monst_info(me, store_m, univ.scenario);
	return true;
}

//creature_data_type *which_m; // if nullptr, show full roster
//short mode; // if 1, full roster, else use monster from store_m
void display_monst(short array_pos,cCreature *which_m,short mode) {
	using namespace std::placeholders;
	position = array_pos;
	full_roster = false;
	cCreature store_m;
	if(mode == 1) full_roster = true;
	else store_m = *which_m;
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "monster-info";
		spec.title = "Monster Info";
		spec.list = false;
		cDialog dlg(*ResMgr::dialogs.get("monster-info"));
		auto refresh = [&spec, &dlg]() {
			spec.stats.clear();
			spec.paragraphs.clear();
			spec.toggles.clear();
			add_stat(spec, "Name", ctrl_text(dlg, "name"));
			add_stat(spec, "Level", ctrl_text(dlg, "lvl"));
			add_stat(spec, "Health", ctrl_text(dlg, "hp"));
			add_stat(spec, "Magic Pts.", ctrl_text(dlg, "sp"));
			add_stat(spec, "Armor", ctrl_text(dlg, "def"));
			add_stat(spec, "Skill", ctrl_text(dlg, "skill"));
			add_stat(spec, "Morale", ctrl_text(dlg, "morale"));
			add_stat(spec, "Speed", ctrl_text(dlg, "ap"));
			add_stat(spec, "Attack #1", ctrl_text(dlg, "attack1"));
			add_stat(spec, "Attack #2", ctrl_text(dlg, "attack2"));
			add_stat(spec, "Attack #3", ctrl_text(dlg, "attack3"));
			add_stat(spec, "Mage Level", ctrl_text(dlg, "mage"));
			add_stat(spec, "Priest Level", ctrl_text(dlg, "priest"));
			add_stat(spec, "Ability 1", ctrl_text(dlg, "abil1"));
			add_stat(spec, "Ability 2", ctrl_text(dlg, "abil2"));
			add_stat(spec, "Ability 3", ctrl_text(dlg, "abil3"));
			add_stat(spec, "Ability 4", ctrl_text(dlg, "abil4"));
			add_stat(spec, "Magic Resist", ctrl_text(dlg, "magic-res"));
			add_stat(spec, "Fire Resist", ctrl_text(dlg, "fire-res"));
			add_stat(spec, "Cold Resist", ctrl_text(dlg, "cold-res"));
			add_stat(spec, "Poison Resist", ctrl_text(dlg, "poison-res"));
			if(dlg.hasControl("guard"))
				spec.toggles.push_back({"guard", "Town guard", ctrl_led(dlg, "guard"), false});
			if(dlg.hasControl("mindless"))
				spec.toggles.push_back({"mindless", "Mindless", ctrl_led(dlg, "mindless"), false});
			if(dlg.hasControl("invuln"))
				spec.toggles.push_back({"invuln", "Invulnerable", ctrl_led(dlg, "invuln"), false});
			if(dlg.hasControl("pic")) {
				auto& pict = dynamic_cast<cPict&>(dlg["pic"]);
				if(pict.getPicType() != PIC_NONE) {
					spec.pic.valid = true;
					spec.pic.num = pict.getPicNum();
					spec.pic.type = static_cast<short>(pict.getPicType());
				}
			}
		};
		if(full_roster)
			display_monst_event_filter(dlg, "none", store_m);
		else put_monst_info(dlg, store_m, univ.scenario);
		refresh();
		moddlg::cBtn left;
		left.id = "left";
		left.label = "Previous";
		left.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn right;
		right.id = "right";
		right.label = "Next";
		right.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn done;
		done.id = "done";
		done.label = "Done";
		done.role = moddlg::BTN_OK;
		if(full_roster) spec.buttons = {left, right, done};
		else spec.buttons = {done};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_alias = [](moddlg::cSpec&, const std::string& id, long) {
			return id == "guard" || id == "mindless" || id == "invuln";
		};
		bool roster_nav = full_roster;
		spec.on_button = [roster_nav, &dlg, &store_m, refresh](moddlg::cSpec&, const std::string& id, long) {
			if(!roster_nav || (id != "left" && id != "right")) return false;
			display_monst_event_filter(dlg, id, store_m);
			refresh();
			return true;
		};
		moddlg::show(spec);
		return;
	}
	
	cDialog monstInfo(*ResMgr::dialogs.get("monster-info"));
	auto event_filter = std::bind(display_monst_event_filter, _1, _2,std::ref(store_m));
	monstInfo["done"].attachClickHandler(std::bind(&cDialog::toast, &monstInfo, true));
	monstInfo.attachClickHandlers(event_filter, {"left", "right"});
	// Also add the click handler to the LEDs to suppress normal LED behaviour
	monstInfo.attachClickHandlers(event_filter, {"guard", "mindless", "invuln"});
	
	if(full_roster) {
		// This is a bit hacky - call event handler with dummy ID to ensure the monster details are correctly populated.
		display_monst_event_filter(monstInfo, "none", store_m);
	} else {
		monstInfo["left"].hide();
		monstInfo["right"].hide();
	}
	put_monst_info(monstInfo, store_m, univ.scenario);
	
	monstInfo.run();
}

// TODO: Create a dedicated dialog for alchemy info
static bool display_alchemy_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	std::string get_text;
	
	if(item_hit == "done") {
		me.toast(true);
		return true;
	} else if(item_hit == "left") {
		cur_entry = (cur_entry == 3) ? num_entries + 2 : cur_entry - 1;
	} else if(item_hit == "right") {
		cur_entry = (cur_entry == num_entries + 2) ? 3 : cur_entry + 1;
	}
	get_text = get_str("alchemy", cur_entry);
	me["str"].setText(get_text);
	return true;
}

void display_alchemy() {
	if(recording){
		record_action("display_alchemy", "");
	}
	std::string get_text;
	
	cur_entry = 3;
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "alchemy";
		spec.title = get_str("alchemy", 1);
		spec.pic = {24, static_cast<short>(PIC_DLOG), true};
		spec.fullscreen = true;
		// One large, vertically scrolling reference page beats paging through
		// thirty separate snippets, especially for looking up a recipe.
		long entries = util::lexical_cast<long>(get_str("alchemy", 2));
		for(long i = 0; i < entries; i++)
			spec.paragraphs.push_back(get_str("alchemy", 3 + i));
		spec.buttons = {ok_button("done", "Done")};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		moddlg::show(spec);
		return;
	}
	
	cDialog alchemy(*ResMgr::dialogs.get("many-str"));
	alchemy.attachClickHandlers(display_alchemy_event_filter, {"done", "left", "right"});
	
	get_text = get_str("alchemy", 1);
	alchemy["title"].setText(get_text);
	get_text = get_str("alchemy", 2);
	num_entries = util::lexical_cast<long>(get_text);
	get_text = get_str("alchemy", cur_entry);
	alchemy["str"].setText(get_text);
	
	alchemy.run();
}

static void display_pc_info(cDialog& me, const short pc_num) {
	std::ostringstream to_draw;
	cPlayer& pc = univ.party[pc_num];
	
	short hit_adj = 0, dam_adj = 0;
	
	to_draw << pc.name << " is carrying " << pc.cur_weight() << " stones out of " << pc.max_weight() << '.';
	me["weight"].setText(to_draw.str());
	clear_sstr(to_draw);
	
	to_draw << pc.cur_health << " out of " << pc.max_health << '.';
	me["hp"].setText(to_draw.str());
	clear_sstr(to_draw);
	to_draw << pc.cur_sp << " out of " << pc.max_sp << '.';
	me["sp"].setText(to_draw.str());
	clear_sstr(to_draw);
	
	for(short i = 0; i < 19; i++) {
		eSkill skill = eSkill(i);
		int bonus = pc.get_prot_level(eItemAbil::BOOST_STAT, i);
		to_draw << pc.skills[skill];
		if(bonus > 0) to_draw << '+' << bonus;
		me[util::lexical_cast<std::string>(skill)].setText(to_draw.str());
		clear_sstr(to_draw);
	}
	me["encumb"].setTextToNum(pc.armor_encumbrance());
	me["name"].setText(pc.name);
	me["lvl"].setTextToNum(pc.level);
	me["xp"].setTextToNum(pc.experience);
	me["skp"].setTextToNum(pc.skill_pts);
	me["progress"].setTextToNum(pc.level * pc.get_tnl());
	pic_num_t pic = pc.which_graphic;
	if(pic >= 100 && pic < 1000)
		dynamic_cast<cPict&>(me["pic"]).setPict(pic - 100,PIC_MONST);
	else dynamic_cast<cPict&>(me["pic"]).setPict(pic,PIC_PC);
	
	// Fight bonuses
	auto weapons = pc.get_weapons();
	auto& weap1 = weapons.first;
	auto& weap2 = weapons.second;
	
	hit_adj = pc.stat_adj(eSkill::DEXTERITY) * 5 - (pc.armor_encumbrance()) * 5
		+ 5 * minmax(-8,8,pc.status[eStatus::BLESS_CURSE]);
	if(!pc.traits[eTrait::AMBIDEXTROUS] && weap2)
		hit_adj -= 25;
	
	// TODO: Perhaps dam_adj and hit_adj calculation should be moved into a function somewhere?
	dam_adj = pc.stat_adj(eSkill::STRENGTH) + minmax(-8,8,pc.status[eStatus::BLESS_CURSE]);
	if(cInvenSlot skill_item = pc.has_abil_equip(eItemAbil::SKILL)) {
		hit_adj += 5 * (skill_item->abil_strength / 2 + 1);
		dam_adj += skill_item->abil_strength / 2;
	}
	if(cInvenSlot skill_item = pc.has_abil_equip(eItemAbil::GIANT_STRENGTH)) {
		dam_adj += skill_item->abil_strength;
		hit_adj += skill_item->abil_strength * 2;
	}
	
	me["weap1a"].setText("No weapon.");
	me["weap1b"].setText("");
	me["weap2a"].setText("No weapon.");
	me["weap2b"].setText("");
	if(weap1) {
		if(!weap1->ident)
			me["weap1a"].setText("Not identified.");
		else {
			// TODO: What's with always putting the percent sign in front?
			if(hit_adj + 5 * weap1->bonus < 0)
				to_draw << "Penalty to hit: %" << hit_adj + 5 * weap1->bonus;
			else to_draw << "Bonus to hit: +%" << hit_adj + 5 * weap1->bonus;
			me["weap1a"].setText(to_draw.str());
			clear_sstr(to_draw);
			to_draw << "Damage: (1-" << weap1->item_level << ") + " << dam_adj + weap1->bonus;
			me["weap1b"].setText(to_draw.str());
			clear_sstr(to_draw);
		}
	}
	if(weap2) {
		if(!weap2->ident)
			me["weap2a"].setText("Not identified.");
		else {
			if(hit_adj + 5 * weap2->bonus < 0)
				to_draw << "Penalty to hit: %" << hit_adj + 5 * weap2->bonus;
			else to_draw << "Bonus to hit: +%" << hit_adj + 5 * weap2->bonus;
			me["weap2a"].setText(to_draw.str());
			clear_sstr(to_draw);
			to_draw << "Damage: (1-" << weap2->item_level << ") + " << dam_adj + weap2->bonus;
			me["weap2b"].setText(to_draw.str());
			clear_sstr(to_draw);
		}
	}
}

static bool give_pc_info_event_filter(cDialog& me, std::string item_hit, short& store_pc_num) {
	if(item_hit == "done") me.toast(true);
	else if(item_hit == "left") {
		int tries = 0;
		do {
			store_pc_num = (store_pc_num == 0) ? univ.party.size() - 1 : store_pc_num - 1;
		} while(univ.party[store_pc_num].main_status != eMainStatus::ALIVE && ++tries < univ.party.size());
		display_pc_info(me, store_pc_num);
	} else if(item_hit == "right") {
		int tries = 0;
		do {
			store_pc_num = (store_pc_num + 1) % univ.party.size();
		} while(univ.party[store_pc_num].main_status != eMainStatus::ALIVE && ++tries < univ.party.size());
		display_pc_info(me, store_pc_num);
	}
	return true;
}

static bool give_pc_extra_info(cDialog& me, std::string item_hit, const short pc) {
	if(item_hit == "seemage") display_pc(pc,0,&me);
	else if(item_hit == "seepriest") display_pc(pc,1,&me);
	else if(item_hit == "trait") pick_race_abil(&univ.party[pc],1,&me);
	else if(item_hit == "seealch") display_alchemy(false,&me);
	return true;
}

void give_pc_info(short pc_num) {
	if(recording){
		record_action("give_pc_info", util::lexical_cast<std::string>(pc_num));
	}
	using namespace std::placeholders;
	std::string str;
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		show_pc_info_modern(pc_num);
		return;
	}
	
	cDialog pcInfo(*ResMgr::dialogs.get("pc-info"));
	pcInfo.attachClickHandlers(std::bind(give_pc_info_event_filter, _1, _2, std::ref(pc_num)), {"done", "left", "right"});
	pcInfo.attachClickHandlers(std::bind(give_pc_extra_info, _1, _2, std::ref(pc_num)), {"seemage", "seepriest", "trait", "seealch"});
	
	for(short i = 0; i < 19; i++) {
		std::string lbl= "lbl" + util::lexical_cast<std::string>(i + 1);
		str = skill_name(eSkill(i));
		pcInfo[lbl].setText(str);
	}
	display_pc_info(pcInfo, pc_num);
	
	pcInfo.run();
}

static bool adventure_notes_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	if(item_hit == "done") me.toast(true);
	else if(item_hit == "left") {
		if(store_page_on == 0)
			store_page_on = (store_num_i - 1) / 3;
		else store_page_on--;
	} else if(item_hit == "right") {
		if(store_page_on == (store_num_i - 1) / 3)
			store_page_on = 0;
		else store_page_on++;
	} else if(item_hit.substr(0,3) == "del") {
		int n = item_hit[3] - '1';
		short which_to_delete = (store_page_on * 3) + n;
		cParty::encIter iter = univ.party.special_notes.begin();
		iter += which_to_delete;
		univ.party.special_notes.erase(iter);
	}
	for(short i = 0; i < 3; i++) {
		std::string n = util::lexical_cast<std::string>(i + 1);
		if(univ.party.special_notes.size() > store_page_on * 3+i) {
			me["str" + n].setText(univ.party.special_notes[store_page_on * 3+i].the_str);
			me["del" + n].show();
		}
		else {
			me["str" + n].setText("");
			me["del" + n].hide();
		}
	}
	return true;
}

void adventure_notes() {
	if(recording){
		record_action("adventure_notes", "");
	}
	store_num_i = 0;
	store_num_i = univ.party.special_notes.size();
	store_page_on = 0;
	if(store_num_i == 0) {
		ASB("Nothing in your journal.");
		print_buf();
		return;
	}
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		show_journal_modern(eJournalSection::ENCOUNTERS);
		return;
	}
	
	cDialog encNotes(*ResMgr::dialogs.get("adventure-notes"));
	encNotes.attachClickHandlers(adventure_notes_event_filter, {"done", "left", "right", "del1", "del2", "del3"});
	
	for(short i = 0; i < 3; i++) {
		std::string n = util::lexical_cast<std::string>(i + 1);
		if(univ.party.special_notes.size() > i) {
			encNotes["str" + n].setText(univ.party.special_notes[i].the_str);
			encNotes["del" + n].show();
		}
		else encNotes["del" + n].hide();
	}
	if(store_num_i <= 3) {
		encNotes["left"].hide();
		encNotes["right"].hide();
	}
	
	encNotes.run();
}

static void put_talk(cDialog& me) {
	if(store_page_on<store_num_i) {
		me["loc"].setText(univ.party.talk_save[store_page_on].in_town);
		me["who"].setText(univ.party.talk_save[store_page_on].who_said);
		me["str1"].setText(univ.party.talk_save[store_page_on].the_str1);
		me["str2"].setText(univ.party.talk_save[store_page_on].the_str2);
	}
}

static bool talk_notes_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	if(item_hit == "done") me.toast(true);
	else if(item_hit == "left") {
		if(store_page_on == 0)
			store_page_on = store_num_i - 1;
		else store_page_on--;
	} else if(item_hit == "right") {
		if(store_page_on == store_num_i - 1)
			store_page_on = 0;
		else store_page_on++;
	} else if(item_hit == "del") {
		univ.party.talk_save.erase(univ.party.talk_save.begin()+store_page_on);
		if(store_page_on == store_num_i - 1)
			store_page_on = 0;
		if(--store_num_i==0) me.toast(true);
		// TODO: if store_num_i==1, we must also hide the right/left buttons
	}
	put_talk(me);
	return true;
}

void talk_notes() {
	if(recording){
		record_action("talk_notes", "");
	}
	if(overall_mode == MODE_TALKING) {
		ASB("Talking notes: Can't read while talking.");
		print_buf();
		return;
	}
	store_num_i = univ.party.talk_save.size();
	store_page_on = 0;
	if(store_num_i == 0) {
		ASB("Nothing in your talk journal.");
		print_buf();
		return;
	}
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		show_journal_modern(eJournalSection::CONVERSATIONS);
		return;
	}
	
	cDialog talkNotes(*ResMgr::dialogs.get("talk-notes"));
	talkNotes.attachClickHandlers(talk_notes_event_filter, {"done", "left", "right", "del"});
	
	put_talk(talkNotes);
	if(store_num_i == 1) {
		talkNotes["left"].hide();
		talkNotes["right"].hide();
	}
	
	talkNotes.run();
}

static bool journal_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	if(item_hit == "done") me.toast(true);
	else if(item_hit == "left") {
		if(store_page_on == 0)
			store_page_on = (store_num_i - 1) / 3;
		else store_page_on--;
	} else if(item_hit == "right") {
		if(store_page_on == (store_num_i - 1) / 3)
			store_page_on = 0;
		else store_page_on++;
	}
	return true;
}

static void fill_journal(cDialog& me) {
	for(int i = 0; i < 3; i++) {
		std::string n = util::lexical_cast<std::string>(i + 1);
		if((long)univ.party.journal.size() > i + (store_page_on * 3)) {
			me["str" + n].setText(univ.party.journal[i].the_str);
			me["day" + n].setText(fmt::format("Day: {}", univ.party.journal[i].day));
		}
		else{
			me["str" + n].setText("");
			me["day" + n].setText("");
		}
	}
}

void journal() {
	if(recording){
		record_action("journal", "");
	}
	
	set_cursor(sword_curs);
	
	// The modern journal shows its empty state itself, so the button always
	// opens a window instead of silently logging to the HUD.
	if(composited_dialogs()) {
		show_journal_modern(eJournalSection::EVENTS);
		return;
	}
	
	if(univ.party.journal.empty()) {
		ASB("Nothing in your events journal.");
		print_buf();
		return;
	}
	
	store_num_i = 0;
	store_num_i = univ.party.journal.size();
	store_page_on = 0;
	
	cDialog journal(*ResMgr::dialogs.get("event-journal"));
	journal.attachClickHandlers(journal_event_filter, {"done", "left", "right"});
	
	fill_journal(journal);
	if(store_num_i <= 3) {
		journal["left"].hide();
		journal["right"].hide();
	}
	
	journal.run();
}

void add_to_journal(short event) {
	if(univ.party.add_to_journal(univ.scenario.journal_strs[event], univ.party.calc_day()))
		ASB("Something was added to your journal.");
}

void put_quest_info(short which_i) {
	cQuest& quest = univ.scenario.quests[which_i];
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "quest-info";
		spec.title = "Quest Info";
		spec.pic = {21, static_cast<short>(PIC_DLOG), true};
		spec.paragraphs.push_back(quest.name);
		if(!quest.descr.empty()) spec.paragraphs.push_back(quest.descr);
		int start = univ.party.active_quests[which_i].start;
		add_stat(spec, "Received on", fmt::format("Day {}", start));
		if(quest.deadline > 0)
			add_stat(spec, "Deadline", fmt::format("Day {}", quest.deadline + int(quest.deadline_is_relative) * start));
		else add_stat(spec, "Deadline", "None");
		add_stat(spec, "Pay", quest.gold > 0 ? fmt::format("{} gold", quest.gold) : "Unknown");
		spec.buttons = {ok_button("done", "Done")};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		moddlg::show(spec);
		return;
	}
	cDialog quest_dlg(*ResMgr::dialogs.get("quest-info"));
	quest_dlg["name"].setText(quest.name);
	quest_dlg["descr"].setText(quest.descr);
	int start = univ.party.active_quests[which_i].start;
	quest_dlg["start"].setText(fmt::format("Day {}", start));
	if(quest.deadline > 0)
		quest_dlg["chop"].setText(fmt::format("Day {}", quest.deadline + int(quest.deadline_is_relative) * start));
	else quest_dlg["chop"].setText("None");
	if(quest.gold > 0)
		quest_dlg["pay"].setText(fmt::format("{} gold", quest.gold));
	else quest_dlg["pay"].setText("Unknown");
	quest_dlg["done"].attachClickHandler(std::bind(&cDialog::toast, &quest_dlg, false));
	quest_dlg.run();
}

static const char* quest_status_label(eQuestStatus status) {
	switch(status) {
		case eQuestStatus::STARTED: return "Active";
		case eQuestStatus::COMPLETED: return "Completed";
		case eQuestStatus::FAILED: return "Failed";
		default: return "Available";
	}
}

void quest_log() {
	set_cursor(sword_curs);
	while(true) {
		moddlg::cSpec spec;
		spec.id = "quest-log";
		spec.title = "Quests & Jobs";
		spec.pic = {21, static_cast<short>(PIC_DLOG), true};
		spec.list = true;
		spec.favourites = false;
		spec.select_closes = false;
		int found = 0;
		for(size_t i = 0; i < univ.scenario.quests.size(); i++) {
			eQuestStatus status = univ.party.active_quests[i].status;
			if(status == eQuestStatus::AVAILABLE) continue;
			const cQuest& quest = univ.scenario.quests[i];
			moddlg::cEntry entry;
			entry.id = "quest" + std::to_string(i);
			entry.label = quest.name.empty() ? fmt::format("Quest {}", i + 1) : quest.name;
			entry.tag = quest_status_label(status);
			int start = univ.party.active_quests[i].start;
			if(status == eQuestStatus::STARTED)
				entry.detail = fmt::format("Started on day {}", start);
			else if(status == eQuestStatus::COMPLETED)
				entry.detail = "Completed";
			else if(status == eQuestStatus::FAILED)
				entry.detail = "Failed";
			entry.highlight = status == eQuestStatus::COMPLETED;
			spec.entries.push_back(std::move(entry));
			found++;
		}
		spec.paragraphs.push_back(found > 0
			? "Select a quest or job to see its details."
			: "You have no active, completed, or failed quests yet.");
		moddlg::cBtn done;
		done.id = "done";
		done.label = "Done";
		done.role = moddlg::BTN_OK;
		spec.buttons = {done};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_select = [](moddlg::cSpec& sp) {
			if(sp.sel >= 0 && sp.sel < static_cast<int>(sp.entries.size()))
				sp.selected_id = sp.entries[sp.sel].id;
		};
		std::string result = moddlg::show(spec);
		if(result.rfind("quest", 0) != 0) return;
		int which = std::atoi(result.substr(5).c_str());
		if(which >= 0 && which < static_cast<int>(univ.scenario.quests.size()))
			put_quest_info(static_cast<short>(which));
	}
}

void put_spec_item_info (short which_i) {
	cStrDlog display_strings(univ.scenario.special_items[which_i].descr,"",
							 univ.scenario.special_items[which_i].name,univ.scenario.intro_pic,PIC_SCEN);
	display_strings.setSound(57);
	display_strings.show();
}

// Callback for recording encounter strings
void cStringRecorder::operator()(cDialog& me) {
	play_sound(0);
	std::string str1, str2;
	univ.get_strs(str1, str2, spec_type, label1, label2);
	if(univ.party.record(note_type, str1, location)){
		give_help(58,0,me);
		ASB("Added to encounter notes.");
	}

	if(!str2.empty())
		univ.party.record(note_type, str2, location);
}

