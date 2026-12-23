
#include <cstdio>
#include <cstring>

#include "client/display.hpp"
#include "scenario/rules_text.hpp"
#include "boe.global.hpp"

#include "universe/universe.hpp"

#include "boe.graphics.hpp"
#include "boe.text.hpp"
#include "boe.items.hpp"
#include "boe.specials.hpp"
#include "boe.party.hpp"
#include "boe.locutils.hpp"
#include "boe.newgraph.hpp"
#include "boe.infodlg.hpp"
#include "sounds.hpp"
#include "boe.monster.hpp"
#include "boe.main.hpp"
#include "mathutil.hpp"
#include "utility.hpp"
#include "dialogxml/dialogs/strdlog.hpp"
#include "dialogxml/dialogs/dialog_host.hpp"
#include "dialogxml/modern/modern.hpp"
#include "dialogxml/dialogs/strchoice.hpp"
#include "dialogxml/dialogs/3choice.hpp"
#include "dialogxml/widgets/message.hpp"
#include <array>
#include "tools/stringutil.hpp"
#include "tools/prefs.hpp"
#include "tools/winutil.hpp"
#include "tools/cursors.hpp"
#include "fileio/resmgr/res_dialog.hpp"
#include "gfx/render_shapes.hpp"
#include <fmt/format.h>

extern short which_combat_type;
extern eGameMode overall_mode;
extern eItemWinMode stat_window;
extern bool boom_anim_active;
extern rectangle d_rects[80];
extern short d_rect_index[80];

extern bool map_visible;
extern cUniverse univ;

extern void draw_map(bool need_refresh);

short selected;

static moddlg::cBtn mk_neutral(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_NEUTRAL;
	return b;
}

static moddlg::cBtn mk_ok(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_OK;
	return b;
}

static moddlg::cBtn mk_cancel(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_CANCEL;
	return b;
}

const int ITEMS_IN_WINDOW = 8;

bool GTP(short item_num) {
	cItem item = univ.scenario.get_stored_item(item_num);
	return univ.party.give_item(item,true);
}
bool silent_GTP(short item_num) {
	cItem item = univ.scenario.get_stored_item(item_num);
	return univ.party.give_item(item,false);
}

void give_gold(short amount,bool print_result) {
	if(amount < 0) return;
	univ.party.gold += amount;
	if(print_result) put_pc_screen();
}

bool take_gold(short amount,bool print_result) {
	if(univ.party.gold < amount)
		return false;
	univ.party.gold -= amount;
	if(print_result) put_pc_screen();
	return true;
}

void give_food(short amount,bool print_result) {
	if(amount < 0) return;
	univ.party.food = univ.party.food + amount;
	if(print_result) put_pc_screen();
}

short take_food(short amount,bool print_result) {
	short shortfall = amount - univ.party.food;
	if(shortfall > 0) {
		univ.party.food = 0;
	}else{
		univ.party.food -= amount;
		shortfall = 0;
	}
	
	if(print_result) put_pc_screen();
	return shortfall;
}

void equip_item(short pc_num,short item_num) {
	if(overall_mode == MODE_COMBAT && univ.party[pc_num].items[item_num].variety == eItemType::FOOD)
		add_string_to_buf("Equip: Not in combat");
	else {
		if(univ.party[pc_num].equip[item_num])
			univ.party[pc_num].unequip_item(item_num, true);
		else if(is_combat() && univ.party[pc_num].items[item_num].variety == eItemType::ARMOR)
			add_string_to_buf("Equip: Not armor in combat");
		else univ.party[pc_num].equip_item(item_num, true);
	}
	if(stat_window == window_for_pc(pc_num))
		put_item_screen(stat_window);
}


void drop_item(short pc_num,short item_num,location where_drop) {
	short s1, s2;
	int spec = -1;
	std::string choice;
	short how_many = 1;
	cItem item_store;
	bool take_dropped_item = true, need_redraw = false;
	location loc;
	
	item_store = univ.party[pc_num].items[item_num];
	if(item_store.ability == eItemAbil::DROP_CALL_SPECIAL)
		spec = item_store.abil_strength;
	
	if(univ.party[pc_num].equip[item_num] && univ.party[pc_num].items[item_num].cursed)
		add_string_to_buf("Drop: Item is cursed.");
	else switch(overall_mode) {
		case MODE_OUTDOORS:
			choice = cChoiceDlog("drop-item-confirm",{"okay","cancel"}).show();
			if(choice == "cancel")
				return;
			add_string_to_buf("Drop: OK");
			if((item_store.type_flag > 0) && (item_store.charges > 1)) {
				how_many = get_num_of_items(item_store.charges);
				if(how_many == item_store.charges)
					univ.party[pc_num].take_item(item_num);
				else univ.party[pc_num].items[item_num].charges -= how_many;
			}
			else univ.party[pc_num].take_item(item_num);
			break;
			
		case MODE_DROP_TOWN: case MODE_DROP_COMBAT:
			loc = where_drop;
			if((item_store.type_flag > 0) && (item_store.charges > 1)) {
				how_many = get_num_of_items(item_store.charges);
				if(how_many <= 0)
					return;
				if(how_many < item_store.charges)
					take_dropped_item = false;
				item_store.charges = how_many;
			}
			if(place_item(item_store,loc,true)) {
				add_string_to_buf("Drop: Item put away");
				spec = -1; // Don't call drop specials if it was put away
			} else add_string_to_buf("Drop: OK");
			univ.party[pc_num].items[item_num].charges -= how_many;
			if(take_dropped_item)
				univ.party[pc_num].take_item(item_num);
			break;
		default: //should never be reached
			break;
	}
	if(spec >= 0)
		while(how_many--)
			run_special(eSpecCtx::DROP_ITEM, eSpecCtxType::SCEN, spec, where_drop, &s1, &s2, &need_redraw);
	if(need_redraw)
		draw_terrain(0);
}

bool place_item(cItem item,location where,bool contained) {
	if(contained && !is_container(where))
		contained = false;
	
	bool is_pushable_ctr = contained && (univ.town.is_barrel(where.x,where.y) || univ.town.is_crate(where.x,where.y));
	
	for(short i = 0; i < univ.town.items.size(); i++)
		if(univ.town.items[i].variety == eItemType::NO_ITEM) {
			univ.town.items[i] = item;
			univ.town.items[i].item_loc = where;
			univ.town.items[i].contained = contained;
			univ.town.items[i].held = is_pushable_ctr;
			reset_item_max();
			return univ.town.items[i].contained;
		}
	univ.town.items.push_back(item);
	univ.town.items.back().item_loc = where;
	univ.town.items.back().contained = contained;
	univ.town.items.back().held = is_pushable_ctr;
	reset_item_max();
	return univ.town.items.back().contained;
}

cItem item_store;

// Give an item directly to a chosen PC. The HUD's give-target mode uses this
// instead of select_pc(), but the rules (capacity, adjacency, stacking) are the
// same ones select_pc() validates.
bool give_item_to(short pc_num, short item_num, short who_to) {
	if(!univ.party.valid_index(pc_num) || !univ.party.valid_index(who_to))
		return false;
	if(item_num < 0 || item_num >= cPlayer::INVENTORY_SIZE)
		return false;
	if(univ.party[pc_num].equip[item_num] && univ.party[pc_num].items[item_num].cursed) {
		add_string_to_buf("Give: Item is cursed.");
		return false;
	}
	if(who_to == pc_num)
		return false;

	item_store = univ.party[pc_num].items[item_num];
	if(overall_mode == MODE_COMBAT && univ.party[who_to].is_alive()
		&& !adjacent(univ.party[pc_num].combat_pos, univ.party[who_to].combat_pos)) {
		ASB("Can't give: must be adjacent with enough carrying capacity.", 2);
		return false;
	}
	eBuyStatus can = univ.party[who_to].can_give_item(item_store);
	if(can != eBuyStatus::OK) {
		switch(can) {
			case eBuyStatus::TOO_HEAVY:
				ASB("Can't give: item too heavy.");
				break;
			case eBuyStatus::NO_SPACE:
				ASB("Can't give: no item slot.");
				break;
			case eBuyStatus::DEAD:
				ASB("Can't give: recipient is not active.");
				break;
			default:
				ASB("Can't give: no one has the carrying capacity.", 2);
				break;
		}
		return false;
	}

	bool take_given_item = true;
	if((item_store.type_flag > 0) && (item_store.charges > 1)) {
		short how_many = get_num_of_items(item_store.charges);
		if(how_many <= 0)
			return false;
		if(how_many < item_store.charges)
			take_given_item = false;
		univ.party[pc_num].items[item_num].charges -= how_many;
		item_store.charges = how_many;
	}
	eBuyStatus give_status = univ.party[who_to].give_item(item_store,0);
	if(give_status != eBuyStatus::OK) {
		// Should be impossible after can_give_item(), but don't take the item if it happens.
		showFatalError("Unexpectedly failed to give item!");
		return false;
	}
	if(take_given_item)
		univ.party[pc_num].take_item(item_num);
	return true;
}

void give_thing(short pc_num, short item_num) {
	if(!univ.party.valid_index(pc_num) || item_num < 0 || item_num >= cPlayer::INVENTORY_SIZE)
		return;
	if(univ.party[pc_num].equip[item_num] && univ.party[pc_num].items[item_num].cursed) {
		add_string_to_buf("Give: Item is cursed.");
		return;
	}
	item_store = univ.party[pc_num].items[item_num];
	short who_to = select_pc(eSelectPC::ONLY_CAN_GIVE_FROM_ACTIVE,"Give item to who?");
	// No party members can receive the item:
	if(who_to == univ.no_active_pc() + 2){
		if(overall_mode == MODE_COMBAT){
			ASB("Can't give: must be adjacent with enough carrying capacity.", 2);
		}else{
			ASB("Can't give: no one has the carrying capacity.", 2);
		}
	}
	if((who_to < univ.no_active_pc()) && (who_to != pc_num))
		give_item_to(pc_num, item_num, who_to);
}

// Procedure only ready for town and outdoor
short dist_from_party(location where) {
	short store = 1000;
	
	if(is_combat()) {
		for(auto& pc : univ.party)
			if(pc.main_status == eMainStatus::ALIVE)
				store = min(store,dist(pc.combat_pos,where));
	}
	else store = dist(univ.party.town_loc,where);
	
	return store;
}

// This marks the item as taken so that it won't show up again when the party returns to this town
void set_item_flag(cItem* item) {
	if((item->is_special > 0) && (item->is_special < 65)) {
		item->is_special--;
		univ.town->set_item_taken(item->is_special);
		item->is_special = 0;
	}
}

//short pc_num; // if 6, any
short get_item(location place,short pc_num,bool check_container) {
	short taken = 0;
	bool item_near = false;
	short mass_get = 1;
	
	for(short i = 0; i < univ.town.monst.size(); i++)
		if(univ.town.monst[i].is_alive() && !univ.town.monst[i].is_friendly()
			&& (can_see_light(place,univ.town.monst[i].cur_loc,sight_obscurity) < 5))
			mass_get = 0;
	
	for(short i = 0; i < univ.town.items.size(); i++)
		if(univ.town.items[i].variety != eItemType::NO_ITEM)
			if(((adjacent(place,univ.town.items[i].item_loc)) ||
				 (mass_get == 1 && !check_container &&
				  ((dist(place,univ.town.items[i].item_loc) <= 4) || ((is_combat()) && (which_combat_type == 0)))
				  && (can_see_light(place,univ.town.items[i].item_loc,sight_obscurity) < 5)))
				&& ((!univ.town.items[i].contained) || (check_container))) {
				taken = 1;
				
				if(univ.town.items[i].value < 2)
					univ.town.items[i].ident = true;
				item_near = true;
			}
	if(item_near)
		if(display_item(place,pc_num,mass_get,check_container)) { // if true, there was a theft
			for(short i = 0; i < univ.town.monst.size(); i++)
				if(univ.town.monst[i].is_alive() && univ.town.monst[i].is_friendly()
					&& (can_see_light(place,univ.town.monst[i].cur_loc,sight_obscurity) < 5)) {
					make_town_hostile();
					add_string_to_buf("Your crime was seen!");
					break;
				}
		}
	
	if(pc_num != 10) {
		if(taken == 0)
			add_string_to_buf("Get: nothing here");
		else add_string_to_buf("Get: OK");
	}
	
	reset_item_max();
	
	return taken;
	
}

void make_town_hostile() {
	set_town_attitude(0, -1, eAttitude::HOSTILE_A);
	return;
}

// Set Attitude node adapted from *i, meant to replace make_town_hostile node
void set_town_attitude(short lo,short hi,eAttitude att) {
	short num;
	
	if(is_combat() && which_combat_type == 0)
		return;

	give_help(53,0);

	static std::set<eAttitude> hostile_attitudes = { eAttitude::HOSTILE_A, eAttitude::HOSTILE_B };
	univ.town.monst.hostile = hostile_attitudes.count(att);

	long long num_monst = univ.town.monst.size();
	
	// Nice smart indexing, like Python :D
	if(lo <= -num_monst)
		lo = 0;
	if(lo < 0)
		lo = num_monst + lo;
	if(hi <= -num_monst)
		hi = 0;
	if(hi < 0)
		hi = num_monst + hi;
	if(hi < lo)
		std::swap(lo, hi);
	
	for(short i = lo; i <= hi; i++) {
		if(univ.town.monst[i].is_alive() && univ.town.monst[i].summon_time == 0){
			univ.town.monst[i].attitude = att;
			num = univ.town.monst[i].number;
			// If made hostile, make mobile
			if(!univ.town.monst[i].is_friendly()) {
				univ.town.monst[i].mobility = 1;
				// If a "guard", give a power boost
				if(univ.scenario.scen_monsters[num].guard) {
					univ.town.monst[i].active = eCreatureStatus::ALERTED;
					univ.town.monst[i].health *= 3;
					univ.town.monst[i].status[eStatus::HASTE_SLOW] = 8;
					univ.town.monst[i].status[eStatus::BLESS_CURSE] = 8;
				}
				
			}
		}
	}
	
	// In some towns, doin' this'll getcha' killed.
	// (Or something else! Killing the party would be the responsibility of whatever special node is called.)
	if(univ.town.monst.hostile && univ.town->spec_on_hostile >= 0)
		run_special(eSpecCtx::TOWN_HOSTILE, eSpecCtxType::TOWN, univ.town->spec_on_hostile, univ.party.town_loc);
}

// TODO: Set town status to "dead"? Could reuse above with magic att (eg -1), or write new function.


static void put_item_graphics(cDialog& me, size_t& first_item_shown, short& current_getting_pc, const std::vector<cItem*>& item_array, size_t pc_page) {
	cItem item;
	char key_stash[2] = "a";
	const short no_pc = univ.no_active_pc();
	
	// First make sure all arrays for who can get stuff are in order.
	if(current_getting_pc != no_pc && (univ.party[current_getting_pc].main_status != eMainStatus::ALIVE
			|| !univ.party[current_getting_pc].has_space())) {
	 	current_getting_pc = no_pc;
	 	
	}
	
	for(short i = 0; i < 6; i++) {
		// Each visible slot maps to a party member based on the current page
		short pc_num = short(pc_page * 6 + i);
		std::ostringstream sout;
		sout << "pc" << i + 1;
		std::string id = sout.str();
		if(pc_num < univ.party.size() && univ.party[pc_num].main_status == eMainStatus::ALIVE && univ.party[pc_num].has_space()
		   && ((!is_combat()) || (univ.cur_pc == pc_num))) {
			if(current_getting_pc == no_pc)
				current_getting_pc = pc_num;
			me[id].show();
			sout << "-g";
			// Show the PC's picture by the button
			pic_num_t pic = univ.party[pc_num].which_graphic;
			if(pic >= 100 && pic < 1000)
				dynamic_cast<cPict&>(me[sout.str()]).setPict(pic - 100,PIC_MONST);
			else dynamic_cast<cPict&>(me[sout.str()]).setPict(pic,PIC_PC);
			dynamic_cast<cPict&>(me[sout.str()]).show();
		} else {
			me[id].hide();
			sout << "-g";
			me[sout.str()].hide();
		}
		if(current_getting_pc == pc_num)
			me.addLabelFor(id, "*   ", LABEL_LEFT, 7, true);
		else me.addLabelFor(id,"    ", LABEL_LEFT, 7, true);
	}
	// PC grid paging controls, only visible for parties larger than six
	if(univ.party.size() > 6) {
		me["pc-left"].show();
		me["pc-right"].show();
	} else {
		me["pc-left"].hide();
		me["pc-right"].hide();
	}
	
	// darken arrows, as appropriate
	if(first_item_shown == 0)
		me["up"].hide();
	else me["up"].show();
	if(item_array.size() <= ITEMS_IN_WINDOW || first_item_shown > item_array.size() - (ITEMS_IN_WINDOW-1))
		me["down"].hide();
	else me["down"].show();
	
	me["gold"].hide();
	me["gold-label"].hide();
	for(cItem* item : item_array){
		if(item->variety == eItemType::GOLD && !item->property){
			me["gold"].show();
			me["gold-label"].show();
			break;
		}
	}

	for(short i = 0; i < ITEMS_IN_WINDOW; i++) {
		std::ostringstream sout;
		sout << "item" << i + 1;
		std::string pict = sout.str() + "-g", name = sout.str() + "-name";
		std::string detail = sout.str() + "-detail", weight = sout.str() + "-weight";
		std::string key = sout.str() + "-key";
		key_stash[0] = 'a' + i;
		
		// TODO: Rework this so that no exceptions are required
		if(i + first_item_shown < item_array.size() && item_array[i + first_item_shown]->variety != eItemType::NO_ITEM) {
			// display an item in window
			me[pict].show();
			item = *item_array[i + first_item_shown];
			me[name].setText(item.ident ? item.full_name : item.name);
			// TODO: Party sheet items
			cPict& pic = dynamic_cast<cPict&>(me[pict]);
			if(item.graphic_num >= 1000)
				pic.setPict(item.graphic_num - 1000, PIC_CUSTOM_ITEM);
			else pic.setPict(item.graphic_num, PIC_ITEM);
			me[detail].setText(item.interesting_string());
			me[weight].setText(fmt::format("Weight: {}", item.item_weight()));
			me[key].setText(key_stash);
		} else { // erase the spot
			me[pict].hide();
			me[name].setText("");
			me[detail].setText("");
			me[weight].setText("");
			me[key].setText("");
		}
	}
	
	if(current_getting_pc != no_pc) {
		auto& who = univ.party[current_getting_pc];
		me["prompt"].setText(fmt::format("{} is carrying {} out of {}.", who.name, who.cur_weight(), who.max_weight()));
	}
}


static bool display_item_event_filter(cDialog& me, std::string id, size_t& first_item_shown, short& current_getting_pc, std::vector<cItem*>& item_array, bool allow_overload, size_t& pc_page) {
	cItem item;
	
	if(id == "done") {
		me.toast(true);
	} else if(id == "up") {
		if(first_item_shown > 0) {
			first_item_shown -= ITEMS_IN_WINDOW;
			put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
		}
	} else if(id ==  "down") {
		if(first_item_shown + ITEMS_IN_WINDOW < item_array.size()) {
			first_item_shown += ITEMS_IN_WINDOW;
			put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
		}
	} else if(id == "gold"){
		// Get all gold
		for(int i = item_array.size() - 1; i >= 0; --i){
			item = *item_array[i];
			if(item.variety != eItemType::GOLD || item.property) continue;
			if(item.item_level > 3000)
				item.item_level = 3000;
			set_item_flag(&item);
			give_gold(item.item_level,false);
			*item_array[i] = cItem();
			item_array.erase(item_array.begin() + i);
		}
		play_sound(39); // formerly force_play_sound
		put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
	}
	else if(id == "pc-left" || id == "pc-right") {
		// Page through the PC grid (parties larger than six)
		if(id == "pc-left" && pc_page > 0) pc_page--;
		else if(id == "pc-right" && (pc_page + 1) * 6 < univ.party.size()) pc_page++;
		put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
	}
	else if(id.substr(0,2) == "pc") {
		current_getting_pc = short(pc_page * 6 + (id[2] - '1'));
		put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
	} else {
		if(current_getting_pc == univ.no_active_pc()) return true;
		size_t item_hit;
		item_hit = id[4] - '1';
		item_hit += first_item_shown;
		if(item_hit >= item_array.size()) return true;
		item = *item_array[item_hit];
		if(item.property) {
			if(!me.getResult<bool>()) {
				std::string choice = cChoiceDlog("steal-item",{"steal","leave"}, &me).show();
				if(choice == "leave") return true;
				me.setResult(true);
			}
			item.property = false;
		}
		
		if(item.variety == eItemType::GOLD) {
			if(item.item_level > 3000)
				item.item_level = 3000;
			set_item_flag(&item);
			give_gold(item.item_level,false);
			play_sound(39); // formerly force_play_sound
		} else if(item.variety == eItemType::FOOD) {
			give_food(item.item_level,false);
			set_item_flag(&item);
			play_sound(62); // formerly force_play_sound
		} else if(item.variety == eItemType::SPECIAL) {
			univ.party.spec_items.insert(item.item_level);
			set_item_flag(&item);
		} else if(item.variety == eItemType::QUEST) {
			univ.party.active_quests[item.item_level].status = eQuestStatus::STARTED;
			univ.party.active_quests[item.item_level].start = univ.party.calc_day();
			univ.party.active_quests[item.item_level].source = -1;
			set_item_flag(&item);
		} else {
			if(!allow_overload && item.item_weight() > univ.party[current_getting_pc].free_weight()) {
				play_sound(41);
				me["prompt"].setText("It's too heavy to carry.");
				give_help(38,0,me);
				return true;
			}
			
			set_item_flag(&item);
			play_sound(0); // formerly force_play_sound
			int flags = GIVE_DO_PRINT;
			if(allow_overload)
				flags |= GIVE_ALLOW_OVERLOAD;
			univ.party[current_getting_pc].give_item(item, flags);
		}
		*item_array[item_hit] = cItem();
		item_array.erase(item_array.begin() + item_hit);
		put_item_graphics(me, first_item_shown, current_getting_pc, item_array, pc_page);
	}
	return true;
}

// Returns true if a theft committed
//pc_num;  // < 6 - this pc only  6 - any pc
//short mode; // 0 - adjacent  1 - all in sight
bool display_item(location from_loc,short /*pc_num*/,short mode, bool check_container) {
//	short item_array[130];
	std::vector<cItem*> item_array;
	
	set_cursor(sword_curs);
	
	short current_getting_pc = univ.cur_pc;
	
	for(short i = 0; i < univ.town.items.size(); i++)
		if(univ.town.items[i].variety != eItemType::NO_ITEM) {
			if(((adjacent(from_loc,univ.town.items[i].item_loc)) ||
				 (mode == 1 && !check_container &&
				  ((dist(from_loc,univ.town.items[i].item_loc) <= 4) || ((is_combat()) && (which_combat_type == 0)))
				  && (can_see_light(from_loc,univ.town.items[i].item_loc,sight_obscurity) < 5))) &&
				(univ.town.items[i].contained == check_container) &&
				((!check_container) || (univ.town.items[i].item_loc == from_loc))) {
				item_array.push_back(&univ.town.items[i]);
			}
		}
	
	bool stole_something = false;
	if(check_container)
		stole_something = show_get_items("Looking in container:", item_array, current_getting_pc);
	else if(mode == 0)
		stole_something = show_get_items("Getting all adjacent items:", item_array, current_getting_pc);
	else stole_something = show_get_items("Getting all nearby items:", item_array, current_getting_pc);
	
	put_item_screen(stat_window);
	put_pc_screen();
	
	return stole_something;
}


namespace {

struct get_items_state {
	std::vector<cItem*>& items;
	short current_pc;
	bool overload;
	bool stole = false;
	size_t first_item_shown = 0; // legacy page, for replay aliases
	size_t pc_page = 0;
	std::vector<size_t> entry_items; // spec entry index -> items index
};

static bool get_items_pc_eligible(short pc) {
	if(pc < 0 || pc >= static_cast<short>(univ.party.size())) return false;
	const cPlayer& who = univ.party[pc];
	return who.main_status == eMainStatus::ALIVE && who.has_space()
		&& (!is_combat() || univ.cur_pc == pc);
}

static void get_items_refresh(moddlg::cSpec& spec, get_items_state& st) {
	if(!get_items_pc_eligible(st.current_pc)) {
		st.current_pc = univ.no_active_pc();
		for(size_t i = 0; i < univ.party.size(); i++)
			if(get_items_pc_eligible(static_cast<short>(i))) {
				st.current_pc = static_cast<short>(i);
				break;
			}
	}

	st.entry_items.clear();
	spec.entries.clear();
	for(size_t i = 0; i < st.items.size(); i++) {
		cItem& item = *st.items[i];
		if(item.variety == eItemType::NO_ITEM) continue;
		moddlg::cEntry entry;
		entry.id = "getitem" + std::to_string(i);
		entry.label = item.ident ? item.full_name : item.name;
		entry.detail = item.interesting_string();
		entry.tag = fmt::format("Wt {}", item.item_weight());
		if(item.graphic_num >= 1000) {
			entry.pic = item.graphic_num - 1000;
			entry.pic_type = PIC_CUSTOM_ITEM;
		} else {
			entry.pic = item.graphic_num;
			entry.pic_type = PIC_ITEM;
		}
		entry.enabled = st.current_pc != univ.no_active_pc();
		st.entry_items.push_back(i);
		spec.entries.push_back(std::move(entry));
	}

	spec.chip_rows.clear();
	moddlg::cChipRow row;
	row.label = "Give to:";
	row.height = 40;
	for(size_t i = 0; i < univ.party.size(); i++) {
		const cPlayer& who = univ.party[i];
		moddlg::cChip chip;
		chip.id = "pc" + std::to_string(i + 1);
		chip.pic = who.which_graphic;
		chip.enabled = get_items_pc_eligible(static_cast<short>(i));
		chip.active = st.current_pc == static_cast<short>(i);
		if(chip.enabled)
			chip.value = fmt::format("{}/{}", who.cur_weight(), who.max_weight());
		else if(who.main_status != eMainStatus::ALIVE)
			chip.value = "Dead";
		else chip.value = "Full";
		row.chips.push_back(std::move(chip));
	}
	spec.chip_rows.push_back(std::move(row));

	if(st.current_pc != univ.no_active_pc()) {
		const cPlayer& who = univ.party[st.current_pc];
		spec.feedback = fmt::format("{} is carrying {} out of {}.",
			who.name, who.cur_weight(), who.max_weight());
	} else {
		spec.feedback = "No one can carry anything.";
	}

	spec.buttons.clear();
	bool has_gold = false;
	for(cItem* item : st.items)
		if(item && item->variety == eItemType::GOLD && !item->property)
			has_gold = true;
	if(has_gold) {
		moddlg::cBtn gold;
		gold.id = "gold";
		gold.label = "Get all gold";
		gold.role = moddlg::BTN_NEUTRAL;
		spec.buttons.push_back(gold);
	}
	moddlg::cBtn done;
	done.id = "done";
	done.label = "Done";
	done.role = moddlg::BTN_OK;
	spec.buttons.push_back(done);
	spec.default_btn.clear(); // item rows are actions, not a default selection
	spec.escape_btn = "done";
}

static void get_items_give(moddlg::cSpec& spec, get_items_state& st, size_t item_index) {
	if(item_index >= st.items.size()) return;
	cItem* item = st.items[item_index];
	if(!item || item->variety == eItemType::NO_ITEM) return;
	if(st.current_pc == univ.no_active_pc()) {
		spec.feedback = "Select who should take it.";
		return;
	}

	cItem copy = *item;
	if(copy.property) {
		std::string choice = cChoiceDlog("steal-item", {"steal", "leave"}).show();
		if(choice == "leave") return;
		st.stole = true;
		copy.property = false;
	}

	if(copy.variety == eItemType::GOLD) {
		if(copy.item_level > 3000) copy.item_level = 3000;
		set_item_flag(&copy);
		give_gold(copy.item_level, false);
		play_sound(39);
	} else if(copy.variety == eItemType::FOOD) {
		give_food(copy.item_level, false);
		set_item_flag(&copy);
		play_sound(62);
	} else if(copy.variety == eItemType::SPECIAL) {
		univ.party.spec_items.insert(copy.item_level);
		set_item_flag(&copy);
	} else if(copy.variety == eItemType::QUEST) {
		univ.party.active_quests[copy.item_level].status = eQuestStatus::STARTED;
		univ.party.active_quests[copy.item_level].start = univ.party.calc_day();
		univ.party.active_quests[copy.item_level].source = -1;
		set_item_flag(&copy);
	} else {
		if(!st.overload && copy.item_weight() > univ.party[st.current_pc].free_weight()) {
			play_sound(41);
			spec.feedback = "It's too heavy to carry.";
			return;
		}
		set_item_flag(&copy);
		play_sound(0);
		int flags = GIVE_DO_PRINT;
		if(st.overload) flags |= GIVE_ALLOW_OVERLOAD;
		univ.party[st.current_pc].give_item(copy, flags);
	}

	*item = cItem();
	st.items.erase(st.items.begin() + item_index);
	spec.sel = -1;
	get_items_refresh(spec, st);
}

static void get_items_all_gold(moddlg::cSpec& spec, get_items_state& st) {
	for(int i = static_cast<int>(st.items.size()) - 1; i >= 0; --i) {
		cItem& item = *st.items[i];
		if(item.variety != eItemType::GOLD || item.property) continue;
		if(item.item_level > 3000) item.item_level = 3000;
		set_item_flag(&item);
		give_gold(item.item_level, false);
		item = cItem();
		st.items.erase(st.items.begin() + i);
	}
	play_sound(39);
	spec.sel = -1;
	get_items_refresh(spec, st);
}

static void get_items_select_pc(moddlg::cSpec& spec, get_items_state& st, short pc) {
	if(!get_items_pc_eligible(pc)) return;
	st.current_pc = pc;
	spec.sel = -1;
	get_items_refresh(spec, st);
}

static bool show_get_items_modern(std::string titleText, std::vector<cItem*>& itemRefs, short pc_getting, bool overload) {
	get_items_state st {itemRefs, pc_getting, overload};

	moddlg::cSpec spec;
	spec.id = "get-items";
	spec.title = std::move(titleText);
	spec.pic = {2, static_cast<short>(PIC_DLOG), true};
	spec.list = true;
	spec.favourites = false;
	get_items_refresh(spec, st);

	spec.on_select = [&spec, &st](moddlg::cSpec& sp) {
		if(sp.sel < 0 || sp.sel >= static_cast<int>(st.entry_items.size())) return;
		get_items_give(sp, st, st.entry_items[sp.sel]);
	};
	spec.on_chip = [&spec, &st](moddlg::cSpec& sp, const std::string& id) {
		if(id.rfind("pc", 0) != 0) return;
		int n = std::atoi(id.substr(2).c_str()) - 1;
		if(n >= 0 && n < static_cast<int>(univ.party.size()))
			get_items_select_pc(sp, st, static_cast<short>(n));
	};
	spec.on_button = [&spec, &st](moddlg::cSpec& sp, const std::string& id, long) {
		if(id == "gold") {
			get_items_all_gold(sp, st);
			return true;
		}
		return false; // done closes
	};
	spec.on_alias = [&spec, &st](moddlg::cSpec& sp, const std::string& id, long) -> bool {
		if(id.rfind("getitem", 0) == 0) {
			int n = std::atoi(id.substr(7).c_str());
			if(n >= 0) get_items_give(sp, st, static_cast<size_t>(n));
			return true;
		}
		if(id.size() > 5 && id.rfind("item", 0) == 0 && id.substr(id.size() - 4) == "-key") {
			int n = id[4] - '1';
			get_items_give(sp, st, st.first_item_shown + n);
			return true;
		}
		if(id.rfind("pc", 0) == 0 && id.size() == 3) {
			int n = id[2] - '1';
			int pc = static_cast<int>(st.pc_page * 6) + n;
			if(pc >= 0 && pc < static_cast<int>(univ.party.size()))
				get_items_select_pc(sp, st, static_cast<short>(pc));
			return true;
		}
		if(id == "pc-left") {
			if(st.pc_page > 0) st.pc_page--;
			return true;
		}
		if(id == "pc-right") {
			if((st.pc_page + 1) * 6 < univ.party.size()) st.pc_page++;
			return true;
		}
		if(id == "up") {
			if(st.first_item_shown >= static_cast<size_t>(ITEMS_IN_WINDOW))
				st.first_item_shown -= ITEMS_IN_WINDOW;
			return true;
		}
		if(id == "down") {
			if(st.first_item_shown + ITEMS_IN_WINDOW < st.items.size())
				st.first_item_shown += ITEMS_IN_WINDOW;
			return true;
		}
		return false;
	};

	moddlg::show(spec);
	return st.stole;
}

} // namespace

bool show_get_items(std::string titleText, std::vector<cItem*>& itemRefs, short pc_getting, bool overload) {
	if(composited_dialogs())
		return show_get_items_modern(titleText, itemRefs, pc_getting, overload);
	using namespace std::placeholders;
	size_t first_item = 0;
	size_t pc_page = pc_getting >= 0 && pc_getting < univ.party.size() ? size_t(pc_getting) / 6 : 0;
	
	cDialog itemDialog(*ResMgr::dialogs.get("get-items"));
	auto handler = std::bind(display_item_event_filter, _1, _2, std::ref(first_item), std::ref(pc_getting), std::ref(itemRefs), overload, std::ref(pc_page));
	itemDialog.attachClickHandlers(handler, {"done", "up", "down", "gold", "pc-left", "pc-right"});
	itemDialog.attachClickHandlers(handler, {"pc1", "pc2", "pc3", "pc4", "pc5", "pc6"});
	itemDialog.setResult(false);
	cTextMsg& title = dynamic_cast<cTextMsg&>(itemDialog["title"]);
	
	title.setText(titleText);
	
	for(int i = 1; i <= ITEMS_IN_WINDOW; i++) {
		std::ostringstream sout;
		sout << "item" << i << "-key";
		itemDialog[sout.str()].attachKey({false, static_cast<unsigned char>('`' + i), mod_none});
		itemDialog[sout.str()].attachClickHandler(handler);
	}
	put_item_graphics(itemDialog, first_item, pc_getting, itemRefs, pc_page);
		
	itemDialog.setResult(false); // The result is set to true if the player steals something
	itemDialog.runWithHelp(36, 37);
	
	return itemDialog.getResult<bool>();
	
	
}

void custom_pic_dialog(std::string title, pic_num_t bigpic) {
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "show-map";
		spec.title = title;
		spec.fullscreen = true;
		spec.full_pic = {static_cast<short>(bigpic), static_cast<short>(PIC_CUSTOM_FULL), true};
		spec.buttons = {mk_ok("okay", "OK")};
		spec.default_btn = "okay";
		spec.escape_btn = "okay";
		moddlg::show(spec);
		return;
	}
	cDialog pic_dlg(*ResMgr::dialogs.get("show-map"));
	cControl& okay = pic_dlg["okay"];
	cControl& text = pic_dlg["title"];
	okay.attachClickHandler(std::bind(&cDialog::toast, &pic_dlg, false));
	text.setText(title);
	cPict& map = dynamic_cast<cPict&>(pic_dlg["map"]);
	// We don't provide a way to use non-custom full sheets - why would you want to show standard help graphics?
	map.setPict(bigpic, PIC_CUSTOM_FULL);
	// Now we need to adjust the size to ensure that everything fits correctly.
	map.recalcRect();
	rectangle mapBounds = map.getBounds();
	rectangle btnBounds = okay.getBounds();
	rectangle txtBounds = text.getBounds();
	btnBounds.offset(-btnBounds.left, -btnBounds.top);
	btnBounds.offset(mapBounds.right - btnBounds.width(), mapBounds.bottom + 10);
	okay.setBounds(btnBounds);
	txtBounds.right = mapBounds.right;
	text.setBounds(txtBounds);
	pic_dlg.recalcRect();
	pic_dlg.run();
}

void story_dialog(std::string title, str_num_t first, str_num_t last, eSpecCtxType which_str_type, pic_num_t pic, ePicType pt, short anim_loops, int anim_fps) {
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "story";
		spec.title = title;
		spec.pic = {static_cast<short>(pic), static_cast<short>(pt), true};
		str_num_t cur = first;
		auto refresh = [&spec, &cur, which_str_type]() {
			spec.paragraphs.clear();
			std::string text;
			univ.get_str(text, which_str_type, cur);
			spec.paragraphs.push_back(text);
		};
		refresh();
		spec.buttons = {mk_neutral("left", "Previous"), mk_neutral("right", "Next"), mk_ok("done", "Done")};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_button = [&cur, first, last, refresh](moddlg::cSpec&, const std::string& id, long) {
			if(id == "left") {
				if(cur > first) cur--;
				refresh();
				return true;
			}
			if(id == "right") {
				if(cur >= last) return false;
				cur++;
				refresh();
				return true;
			}
			return false;
		};
		moddlg::show(spec);
		return;
	}
	cDialog story_dlg(*ResMgr::dialogs.get("many-str"));
	dynamic_cast<cPict&>(story_dlg["pict"]).setPict(pic, pt);
	setup_dialog_pict_anim(story_dlg, "pict", anim_loops, anim_fps);
	str_num_t cur = first;
	story_dlg.attachClickHandlers([&cur,first,last,which_str_type](cDialog& me, std::string clicked, eKeyMod) -> bool {
		if(clicked == "left") {
			if(cur > first) cur--;
		} else if(clicked == "done" || cur == last) {
			me.toast(false);
			return true;
		} else if(clicked == "right") {
			cur++;
		}
		std::string text;
		univ.get_str(text, which_str_type, cur);
		me["str"].setText(text);
		return true;
	}, {"left", "right", "done"});
	story_dlg["left"].triggerClickHandler(story_dlg, "left", eKeyMod());
	story_dlg["title"].setText(title);
	story_dlg.run();
}

static bool get_num_of_items_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	if(item_hit == "cancel"){
		me.setResult<int>(0);
		me.toast(false);
	}
	else if(me.toast(true)){
		me.setResult<int>(me["number"].getTextAsNum());
	}
	return true;
}

//town_num; // Will be 0 - 200 for town, 200 - 290 for outdoors
//short sign_type; // terrain type
short get_num_of_items(short max_num) {
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "get-num";
		spec.title = "How many?";
		spec.pic = {2, static_cast<short>(PIC_DLOG), true};
		spec.inputs.push_back({"number", fmt::format("How many? (0-{})", max_num),
			std::to_string(max_num), true, 6, true});
		spec.request_input_focus = true;
		spec.buttons = {mk_cancel("cancel", "Cancel"), mk_ok("okay", "OK")};
		spec.default_btn = "okay";
		spec.escape_btn = "cancel";
		std::string result = moddlg::show(spec);
		if(result != "okay") return 0;
		try {
			int value = std::stoi(spec.inputs.front().value);
			return minmax(0, max_num, static_cast<short>(value));
		} catch(...) {
			return 0;
		}
	}
	
	cDialog numPanel(*ResMgr::dialogs.get("get-num"));
	numPanel["extra-led"].hide();
	numPanel.attachClickHandlers(get_num_of_items_event_filter, {"okay", "cancel"});
	
	numPanel["prompt"].setText(fmt::format("How many? ({}-{})", 0, max_num));
	numPanel["number"].setTextToNum(max_num);
	numPanel.run();
	
	return minmax(0,max_num,numPanel.getResult<int>());
}

void init_mini_map() {
	double map_scale = get_ui_scale_map();
	if (map_scale < 0.1) map_scale = 1.0;
	display().create_minimap(map_scale);
	map_visible=false;
	
	// Create and initialize map gworld
	if(!map_gworld().create(384, 384)) {
		play_sound(2);
		throw std::string("Failed to initialized automap!");
	} else {
		draw_map(true);
	}
}

void place_glands(location where,mon_num_t m_type) {
	cItem store_i;
	cMonster monst;
	
	if(m_type >= 10000)
		monst = univ.party.summons[m_type - 10000];
	else monst = univ.scenario.scen_monsters[m_type];
	
	if((monst.corpse_item >= 0) && (monst.corpse_item < 400) && (get_ran(1,1,100) < monst.corpse_item_chance)) {
		store_i = univ.scenario.get_stored_item(monst.corpse_item);
		place_item(store_i,where);
	}
}

void reset_item_max() {
	while(!univ.town.items.empty() && univ.town.items.back().variety == eItemType::NO_ITEM)
		univ.town.items.pop_back();
}

short item_val(cItem item) {
	if(item.charges == 0)
		return item.value;
	return item.charges * item.value;
}

//// rewrite
//short mode;  // 0 - normal, 1 - force
void place_treasure(location where,short level,short loot,short mode) {
	
	cItem new_item;
	short amt,r1;
	// Make these static const because they are never changed.
	// Saves them being initialized every time the function is called.
	static const short treas_chart[5][6] = {
		{0,-1,-1,-1,-1,-1},
		{1,-1,-1,-1,-1,-1},
		{2,1,1,-1,-1,-1},
		{3,2,1,1,-1,-1},
		{4,3,2,2,1,1}
	};
	static const short treas_odds[5][6] = {
		{10,0,0,0,0,0},
		{50,0,0,0,0,0},
		{60,50,40,0,0,0},
		{100,90,80,70,0,0},
		{100,80,80,75,75,75}
	};
	static const short id_odds[21] = {
		0,10,15,20,25,30,35,
		39,43,47,51,55,59,63,
		67,71,73,75,77,79,81
	};
	static const short max_mult[5][10] = {
		{0,0,0,0,0,0,0,0,0,1},
		{0,0,1,1,1,1,2,3,5,20},
		{0,0,1,1,2,2,4,6,10,25},
		{5,10,10,10,15,20,40,80,100,100},
		{25,25,50,50,50,100,100,100,100,100}
	};
	static const short min_chart[5][10] = {
		{0,0,0,0,0,0,0,0,0,1},
		{0,0,0,0,0,0,0,0,5,20},
		{0,0,0,0,1,1,5,10,15,40},
		{10,10,15,20,20,30,40,50,75,100},
		{50,100,100,100,100,200,200,200,200,200}
	};
	short max,min;
	
	if(loot == 1)
		amt = get_ran(2,1,7) + 1;
	else amt = loot * (get_ran(1,0,10 + (loot * 6) + (level * 2)) + 5);
	
	if(univ.party.get_level() <= 12)
		amt += 1;
	if(univ.party.get_level() <= 60 && amt > 2)
		amt += 2;
	
	if(amt > 3) {
		new_item = univ.scenario.get_stored_item(0);
		new_item.item_level = amt;
		r1 = get_ran(1,1,9);
		if(((loot > 1) && (r1 < 7)) || ((loot == 1) && (r1 < 5)) || (mode == 1)
			|| ((r1 < 6) && (univ.party.get_level() < 30)) || (loot > 2) )
			place_item(new_item,where);
	}
	for(short j = 0; j < 5; j++) {
		r1 = get_ran(1,1,100);
		if((treas_chart[loot][j] >= 0) && (r1 <= treas_odds[loot][j] + check_party_stat(eSkill::LUCK, 0))) {
			r1 = get_ran(1,0,9);
			min = min_chart[treas_chart[loot][j]][r1];
			r1 = get_ran(1,0,9);
			max = (min + level + (2 * (loot - 1)) + (check_party_stat(eSkill::LUCK, 0) / 3)) * max_mult[treas_chart[loot][j]][r1];
			if(get_ran(1,0,1000) == 500) {
				max = 10000;
				min = 100;
			}
			
			// reality check
			if((loot == 1) && (max > 100) && (get_ran(1,0,8) < 7))
				max = 100;
			if((loot == 2) && (max > 200) && (get_ran(1,0,8) < 6))
				max = 200;
			
			
			new_item = univ.scenario.return_treasure(treas_chart[loot][j]);
			if((item_val(new_item) < min) || (item_val(new_item) > max)) {
				new_item = univ.scenario.return_treasure(treas_chart[loot][j]);
				if((item_val(new_item) < min) || (item_val(new_item) > max)) {
					new_item = univ.scenario.return_treasure(treas_chart[loot][j]);
					if(item_val(new_item) > max)
						new_item.variety = eItemType::NO_ITEM;
				}
			}
			
			// not many magic items
			if(mode == 0) {
				if(new_item.magic && (level < 2) && (get_ran(1,0,5) < 3))
					new_item.variety = eItemType::NO_ITEM;
				if(new_item.magic && (level == 2) && (get_ran(1,0,5) < 2))
					new_item.variety = eItemType::NO_ITEM;
				if(new_item.cursed && (get_ran(1,0,5) < 3))
					new_item.variety = eItemType::NO_ITEM;
			}
			
			// if forced, keep dipping until a treasure comes up
			if((mode == 1)	&& (max >= 20)) {
				do new_item = univ.scenario.return_treasure(treas_chart[loot][j]);
				while(new_item.variety == eItemType::NO_ITEM || item_val(new_item) > max);
			}
			
			// Not many cursed items
			if(new_item.cursed && (get_ran(1,0,2) == 1))
				new_item.variety = eItemType::NO_ITEM;
			
			if(new_item.variety != eItemType::NO_ITEM) {
				for(auto& pc : univ.party)
					if((pc.main_status == eMainStatus::ALIVE)
					   && get_ran(1,1,100) < id_odds[pc.skill(eSkill::ITEM_LORE)])
						new_item.ident = true;
				place_item(new_item,where);
			}
		}
	}
}

static bool get_text_response_event_filter(cDialog& me, std::string item_hit, eKeyMod) {
	me.toast(true);
	if(item_hit == "cancel") me.setResult(std::string {""});
	else me.setResult(me["response"].getText());
	return true;
}

std::string get_text_response(std::string prompt, pic_num_t pic) {
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "get-response";
		spec.title = prompt.empty() ? "Respond" : prompt;
		spec.pic = {static_cast<short>(prompt.empty() ? 16 : pic), static_cast<short>(PIC_DLOG), true};
		if(!prompt.empty()) spec.paragraphs.push_back(prompt);
		spec.inputs.push_back({"response", "You respond:", "", false, 240, true});
		spec.request_input_focus = true;
		spec.buttons = {mk_cancel("cancel", "Cancel"), mk_ok("okay", "OK")};
		spec.default_btn = "okay";
		spec.escape_btn = "cancel";
		std::string result = moddlg::show(spec);
		if(result != "okay") return "";
		std::string text = spec.inputs.front().value;
		std::transform(text.begin(), text.end(), text.begin(), tolower);
		return text;
	}
	
	cDialog strPanel(*ResMgr::dialogs.get("get-response"));
	strPanel.attachClickHandlers(get_text_response_event_filter, {"okay", "cancel"});
	if(!prompt.empty()) {
		dynamic_cast<cPict&>(strPanel["pic"]).setPict(pic);
		strPanel["prompt"].setText(prompt);
	}
	
	strPanel.run();
	// Note: Originally it only changed the first 15 characters.
	std::string result = strPanel.getResult<std::string>();
	std::transform(result.begin(), result.end(), result.begin(), tolower);
	return result;
}

static bool select_pc_pick_filter(cDialog& me, std::string item_hit, eKeyMod, size_t& page, short cancel_val, short all_val) {
	me.toast(true);
	if(item_hit == "pick-all"){
		me.setResult<short>(all_val);
	}else if(item_hit == "cancel"){
		me.setResult<short>(cancel_val);
	}else {
		size_t slot = item_hit[item_hit.length() - 1] - '1';
		me.setResult<short>(short(page * 6 + slot));
	}
	return true;
}

static bool select_pc_page_filter(cDialog& me, std::string item_hit, eKeyMod, size_t& page, size_t n_pages, std::function<void(cDialog&,size_t)> show_page) {
	if(item_hit == "page-up") {
		if(page > 0) page--;
		else return true;
	} else if(item_hit == "page-down") {
		if(page + 1 < n_pages) page++;
		else return true;
	} else return false;
	show_page(me, page);
	return true;
}

// Determines whether PC `i` can be picked under the given selection mode,
// filling in a short description of why not when it can't.
static bool select_pc_can_pick(eSelectPC mode, size_t i, std::string& extra_info) {
	bool can_pick = true;
	extra_info.clear();
	if(univ.party[i].main_status == eMainStatus::ABSENT || univ.party[i].main_status == eMainStatus::FLED)
		can_pick = false;

	if(mode != eSelectPC::ANY && univ.party[i].main_status >= eMainStatus::SPLIT)
		can_pick = false;

	else switch(mode) {
		case eSelectPC::ONLY_CAN_GIVE_FROM_ACTIVE:
			if(i == size_t(univ.cur_pc)){
				can_pick = false;
				break;
			}
			if((overall_mode == MODE_COMBAT) && univ.party[i].is_alive() && !adjacent(univ.party[univ.cur_pc].combat_pos,univ.party[i].combat_pos)) {
				can_pick = false;
				extra_info = "too far away";
				break;
			}
			[[fallthrough]];
		case eSelectPC::ONLY_CAN_GIVE:
			switch(univ.party[i].can_give_item(item_store)){
				case eBuyStatus::TOO_HEAVY:
					extra_info = "item too heavy";
					if(false) // skip first line of fallthrough
				case eBuyStatus::NO_SPACE:
					extra_info = "no item slot";
					can_pick = false;
					break;
				case eBuyStatus::DEAD:
					// Extra info not really needed, and kind of silly to print
					extra_info = "";
					can_pick = false;
					break;
				default:
					break;
			}
			break;
		case eSelectPC::ONLY_LIVING_WITH_ITEM_SLOT:
			if(!univ.party[i].has_space()){
				can_pick = false;
				extra_info = "no item slot";
			}
			if(false) // Skip fallthrough past ONLY_CAN_TRAIN
		case eSelectPC::ONLY_CAN_TRAIN:
			if(univ.party[i].skill_pts){
				extra_info = std::to_string(univ.party[i].skill_pts) + " skill point";
				if(univ.party[i].skill_pts > 1) extra_info += "s";
			}else{
				extra_info = "no skill points";
				can_pick = false;
			}
			[[fallthrough]];
		case eSelectPC::ONLY_LIVING:
			if(univ.party[i].main_status != eMainStatus::ALIVE){
				can_pick = false;
				extra_info = "";
			}
			break;
		case eSelectPC::ONLY_STONE:
			if(univ.party[i].main_status != eMainStatus::STONE){
				can_pick = false;
				extra_info = "";
			}
			break;
		case eSelectPC::ONLY_DEAD:
			if(univ.party[i].main_status == eMainStatus::ALIVE){
				can_pick = false;
				extra_info = "";
			}
			break;
		case eSelectPC::ONLY_CAN_LOCKPICK:{
			if(univ.party[i].main_status != eMainStatus::ALIVE){
				can_pick = false;
				break;
			}
			else if(!univ.party[i].has_abil(eItemAbil::LOCKPICKS)){
				can_pick = false;
				extra_info = "no picks";
				break;
			}
			const cInvenSlot& pick_slot = univ.party[i].has_abil_equip(eItemAbil::LOCKPICKS);
			if(!pick_slot){
				can_pick = false;
				extra_info = "picks not equipped";
				break;
			}else{
				const cItem& picks = *pick_slot;
				std::string pick_name = picks.name;
				if(picks.ident) pick_name = picks.full_name;
				extra_info = fmt::format("{} x{}", pick_name, picks.charges);
			}
		}break;
		// Suppress a compiler warning:
		default:
			break;
	}
	return can_pick;
}

short select_pc(eSelectPC mode, std::string title, eSkill highlight_highest, bool allow_choose_all) {
	using namespace std::placeholders;
	const size_t ROWS_PER_PAGE = 6;
	const size_t n_pcs = univ.party.size();
	const size_t n_pages = (n_pcs + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE;
	// Result sentinel values follow the party size; legacy six-PC parties keep
	// the traditional 6 = cancel, 7 = everyone, 8 = nobody-available codes.
	const short cancel_val = univ.no_active_pc();
	const short all_val = univ.no_active_pc() + 1;
	const short none_val = univ.no_active_pc() + 2;
	size_t page = 0;
	
	set_cursor(sword_curs);
	
	// Per-PC pickability and skill values, computed once for the whole party
	std::vector<bool> can_pick(n_pcs, true);
	std::vector<std::string> extra_info(n_pcs);
	std::vector<short> pc_skills(n_pcs, 0);
	short highest_skill = 0;
	short last_skill = 0;
	bool all_pcs_equal = true;
	bool any_options = false;
	for(size_t i = 0; i < n_pcs; i++) {
		if(!select_pc_can_pick(mode, i, extra_info[i]))
			can_pick[i] = false;
		else any_options = true;
		if(highlight_highest != eSkill::INVALID){
			short skill = univ.party[i].skills[highlight_highest];
			pc_skills[i] = skill;
			if(univ.party[i].is_alive()){
				if(skill > highest_skill) highest_skill = skill;
				if(skill != last_skill) all_pcs_equal = false;
				last_skill = skill;
			}
		}
	}
	
	// Populates the six visible rows with the PCs of the current page
	auto show_page = [&](cDialog& me, size_t new_page) {
		for(size_t slot = 0; slot < ROWS_PER_PAGE; slot++) {
			size_t i = new_page * ROWS_PER_PAGE + slot;
			std::string n = util::lexical_cast<std::string>(slot + 1);
			if(i >= n_pcs) {
				me["pick" + n].hide();
				me["pc" + n].hide();
				continue;
			}
			cControl& row = me["pc" + n];
			row.setColour(me.getDefTextClr());
			row.setText(univ.party[i].name);
			if(highlight_highest != eSkill::INVALID){
				row.appendText(" ({{skill}})");
			}
			if(!extra_info[i].empty()){
				row.appendText(": " + extra_info[i]);
			}
			if(highlight_highest != eSkill::INVALID){
				row.replaceText("{{skill}}", std::to_string(pc_skills[i]));
				if(pc_skills[i] == highest_skill && !all_pcs_equal){
					row.setColour(Colours::LIGHT_GREEN);
				}
			}
			if(!can_pick[i]) {
				me["pick" + n].hide();
				if(extra_info[i].empty())
					row.hide();
				else
					row.show();
			} else {
				me["pick" + n].show();
				row.show();
			}
		}
		if(n_pages > 1)
			me["page-label"].setText(std::to_string(new_page + 1) + "/" + std::to_string(n_pages));
	};
	
	cDialog selectPc(*ResMgr::dialogs.get("select-pc"));
	selectPc.attachClickHandlers(std::bind(select_pc_pick_filter, _1, _2, _3, std::ref(page), cancel_val, all_val),
		{"cancel", "pick1", "pick2", "pick3", "pick4", "pick5", "pick6", "pick-all"});
	if(n_pages > 1) {
		selectPc.attachClickHandlers(std::bind(select_pc_page_filter, _1, _2, _3, std::ref(page), n_pages, show_page),
			{"page-up", "page-down"});
		// Arrow keys also turn pages
		cKey up_key, down_key;
		up_key.spec = true; up_key.k = key_up; up_key.mod = mod_none;
		down_key.spec = true; down_key.k = key_down; down_key.mod = mod_none;
		selectPc["page-up"].attachKey(up_key);
		selectPc["page-down"].attachKey(down_key);
		selectPc["page-up"].show();
		selectPc["page-down"].show();
		selectPc["page-label"].show();
	} else {
		selectPc["page-up"].hide();
		selectPc["page-down"].hide();
		selectPc["page-label"].hide();
	}
	
	// The default title is defined in select-pc.xml
	if(!title.empty())
		selectPc["title"].setText(title);
	
	show_page(selectPc, page);
	
	if(!any_options){
		if(mode == eSelectPC::ONLY_CAN_LOCKPICK){
			ASB("  No one has lockpicks equipped.");
			print_buf();
		}
		if(mode == eSelectPC::ONLY_CAN_TRAIN){
			ASB("  No one has skill points.");
			print_buf();
		}
		return none_val;
	}

	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "select-pc";
		spec.title = title.empty() ? "Select a character" : title;
		spec.list = true;
		spec.favourites = false;
		spec.select_closes = true;
		if(highlight_highest != eSkill::INVALID)
			spec.paragraphs.push_back(fmt::format("Checking: {}", skill_name(highlight_highest)));
		for(size_t i = 0; i < n_pcs; i++) {
			moddlg::cEntry entry;
			entry.id = "pc" + std::to_string(i);
			entry.label = univ.party[i].name;
			entry.pic = univ.party[i].which_graphic;
			entry.pic_type = PIC_PC;
			entry.enabled = can_pick[i];
			if(highlight_highest != eSkill::INVALID)
				entry.tag = std::to_string(pc_skills[i]);
			if(!extra_info[i].empty())
				entry.detail = extra_info[i];
			else if(highlight_highest != eSkill::INVALID && !all_pcs_equal && pc_skills[i] == highest_skill)
				entry.highlight = true;
			spec.entries.push_back(std::move(entry));
		}
		// Skill checks should arrive with the party's best candidate ready to
		// confirm; the player can still choose someone else.
		if(highlight_highest != eSkill::INVALID) {
			int best = -1;
			for(size_t i = 0; i < n_pcs; i++) {
				if(!can_pick[i]) continue;
				if(best < 0 || pc_skills[i] > pc_skills[best]) best = static_cast<int>(i);
			}
			if(best >= 0) spec.sel = best;
		}
		moddlg::cBtn cancel;
		cancel.id = "cancel";
		cancel.label = "Cancel";
		cancel.role = moddlg::BTN_CANCEL;
		spec.buttons.push_back(cancel);
		if(allow_choose_all) {
			moddlg::cBtn all;
			all.id = "pick-all";
			all.label = "Everyone";
			all.role = moddlg::BTN_NEUTRAL;
			spec.buttons.push_back(all);
		}
		spec.escape_btn = "cancel";
		spec.on_select = [](moddlg::cSpec& sp) {
			sp.selected_id = std::to_string(sp.sel);
			sp.select_closes = true;
		};
		size_t alias_page = 0;
		spec.on_alias = [&alias_page, n_pages, n_pcs](moddlg::cSpec& sp, const std::string& id, long) -> bool {
			if(id.rfind("pc", 0) == 0) {
				int pc = std::atoi(id.substr(2).c_str());
				if(pc >= 0 && pc < static_cast<int>(n_pcs)) {
					sp.selected_id = std::to_string(pc);
					sp.select_closes = true;
				}
				return true;
			}
			if(id.rfind("pick", 0) == 0 && id != "pick-all") {
				int slot = id[4] - '1';
				int pc = static_cast<int>(alias_page * 6) + slot;
				if(pc >= 0 && pc < static_cast<int>(n_pcs)) {
					sp.selected_id = std::to_string(pc);
					sp.select_closes = true;
				}
				return true;
			}
			if(id == "pick-all") { sp.selected_id = "pick-all"; sp.select_closes = true; return true; }
			if(id == "cancel") { sp.selected_id = "cancel"; sp.select_closes = true; return true; }
			if(id == "page-up") { if(alias_page > 0) alias_page--; return true; }
			if(id == "page-down") { if(alias_page + 1 < n_pages) alias_page++; return true; }
			return false;
		};
		std::string result = moddlg::show(spec);
		if(result == "cancel" || result.empty()) return cancel_val;
		if(result == "pick-all") return all_val;
		try {
			return static_cast<short>(std::stoi(result));
		} catch(...) {
			return cancel_val;
		}
	}

	if(highlight_highest != eSkill::INVALID){
		selectPc["hint"].replaceText("{{skill}}", skill_name(highlight_highest));
	}else{
		selectPc["hint"].hide();
	}

	if(!allow_choose_all){
		selectPc["pick-all"].hide();
		selectPc["all"].hide();
	}
	
	selectPc.run();
	short item_hit = selectPc.getResult<short>();
	
	return item_hit;
}
