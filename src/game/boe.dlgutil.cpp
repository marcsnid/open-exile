
#include <cstring>
#include <algorithm>
#include <array>
#include <ctime>
#include <iomanip>
#include <string>
#include "tools/stringutil.hpp"
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <fmt/compile.h>

#include "boe.global.hpp"
#include "gamedef/game_def.hpp"

#include "universe/universe.hpp"

#include "boe.dlgutil.hpp"
#include "boe.text.hpp"
#include "boe.town.hpp"
#include "boe.locutils.hpp"
#include "boe.party.hpp"
#include "boe.specials.hpp"
#include "boe.fileio.hpp"
#include "boe.graphics.hpp"
#include "boe.townspec.hpp"
#include "boe.main.hpp"
#include "boe.items.hpp"
#include "boe.consts.hpp"
#include "sounds.hpp"
#include <cstdio>
#include "boe.newgraph.hpp"
#include "boe.infodlg.hpp"
#include "boe.monster.hpp"
#include "utility.hpp"
#include "mathutil.hpp"
#include "dialogxml/dialogs/strdlog.hpp"
#include "dialogxml/dialogs/dialog_host.hpp"
#include "dialogxml/modern/modern.hpp"
#include "imgui.h"
#include "dialogxml/dialogs/choicedlog.hpp"
#include "gfx/render_shapes.hpp"
#include "tools/winutil.hpp"
#include "fileio/fileio.hpp"
#include "fileio/resmgr/res_dialog.hpp"
#include "fileio/resmgr/res_strings.hpp"
#include "dialogxml/widgets/field.hpp"
#include "dialogxml/widgets/scrollbar.hpp"
#include "dialogxml/widgets/button.hpp"
#include "dialogxml/widgets/ledgroup.hpp"
#include "dialogxml/widgets/pict.hpp"
#include "dialogxml/widgets/stack.hpp"
#include "tools/stringutil.hpp"
#include "tools/prefs.hpp"
#include "scenario/shop.hpp"
#include "tools/cursors.hpp"
#include "tools/enum_map.hpp"
#include "replay.hpp"

extern eItemWinMode stat_window;
extern eGameMode overall_mode;
extern bool changed_display_mode;
extern rectangle d_rects[80];
extern short d_rect_index[80];
extern eStatMode stat_screen_mode;
extern long register_flag;
extern long ed_flag,ed_key;
extern location center;
extern std::shared_ptr<cScrollbar> text_sbar,item_sbar,shop_sbar;
extern std::shared_ptr<cButton> done_btn, help_btn;
extern bool map_visible;
extern cUniverse univ;
extern std::map<eSkill,short> skill_max;
extern void give_help_and_record(short help1, short help2, bool help_forced = false);

namespace {
enum class DeferredButtonAction { NONE, SHOP_HELP, SHOP_DONE, TALK_HELP };
DeferredButtonAction deferred_button_action = DeferredButtonAction::NONE;
std::shared_ptr<cButton> deferred_button;

bool begin_deferred_button(const std::shared_ptr<cButton>& btn, DeferredButtonAction action, location p) {
	if(!btn || !btn->isVisible() || !p.in(btn->getBounds())) return false;
	deferred_button = btn;
	deferred_button_action = action;
	if(!btn->beginPress(p)) {
		deferred_button.reset();
		deferred_button_action = DeferredButtonAction::NONE;
		return false;
	}
	return true;
}

moddlg::cBtn mk_neutral(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_NEUTRAL;
	return b;
}

moddlg::cBtn mk_ok(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_OK;
	return b;
}

moddlg::cBtn mk_cancel(const std::string& id, const std::string& label) {
	moddlg::cBtn b;
	b.id = id;
	b.label = label;
	b.role = moddlg::BTN_CANCEL;
	return b;
}

} // namespace

void cancel_shop_talk_press() {
	if(deferred_button) {
		deferred_button->cancelPress();
		deferred_button.reset();
		deferred_button_action = DeferredButtonAction::NONE;
	}
}

void handle_shop_talk_drag(location p) {
	if(deferred_button) deferred_button->dragPress(p);
}

bool handle_shop_talk_release(location p) {
	if(!deferred_button) return false;
	auto btn = deferred_button;
	auto action = deferred_button_action;
	deferred_button.reset();
	deferred_button_action = DeferredButtonAction::NONE;
	if(!btn->endPress(p)) return true; // release consumed, no action
	switch(action) {
		case DeferredButtonAction::SHOP_HELP:
			give_help_and_record(226, 27);
			break;
		case DeferredButtonAction::SHOP_DONE:
			end_shop_mode();
			break;
		case DeferredButtonAction::TALK_HELP:
			give_help_and_record(5, 6, true);
			break;
		default:
			break;
	}
	return true;
}

short sign_mode,person_graphic,store_person_graphic,store_sign_mode;
long num_talk_entries;
char null_string[256] = "";
extern bool party_in_memory;

// Talking vars
eGameMode store_pre_talk_mode;
short store_personality,store_personality_graphic,shop_identify_cost,shop_recharge_amount,shop_recharge_limit;
std::string save_talk_str1, save_talk_str2;
bool talk_end_forced;
rectangle talk_area_rect = {7,19,422,298}, word_place_rect = {44,7,372,257},talk_help_rect = {7,268,23,286};
std::string title_string;
mon_num_t store_monst_type;
short store_m_num;
rectangle dummy_rect = {0,0,0,0};
bool can_save_talk;
short store_talk_face_pic;
int current_talk_node;
bool modern_talk_active = false;

// "Go Back" stack: When pressing the "Go Back" button, we don't just want to reverse through
// the nodes the player has seen, because they might change game state the first time, causing
// you to go backwards to a node that would behave differently than it did before.
// The "Go Back" stack allows you to reverse through exactly what the dialog engine has showed you,
// in a read-only fashion as long as you only go backwards.
struct dialog_history_t {
	bool can_record;

	bool special_node;
	// Store node numbers for shop nodes.
	int node;
	// Store text for normal dialog nodes.
	std::pair<std::string, std::string> text;
};
std::vector<dialog_history_t> dialog_history;

// Shopping vars

// 1 - 499 ... regular items
// 500 alchemy
// 600-620 ... food not used!!!
// 700+ i - that healing
// 800 + - mage spells
// 900 + - priest spells
// n000 + i - magic store n item i
// talk_area_rect and talk_help_rect used for this too
eGameMode store_pre_shop_mode;
extern enum_map(eShopArea, rectangle) shopping_rects[8];
rectangle bottom_help_rects[4] = {{356,6,368,250},{374,6,386,270},{386,6,398,250},{398,6,410,250}};
rectangle shop_name_str = {44,6,56,200};
rectangle shop_frame = {62,10,352,269};
rectangle shop_done_rect = {388,212,411,275};
std::vector<int> shop_array;

cShop active_shop;
short active_shop_num;
short store_cur_pc = -1;

extern void init_inven_rects();
extern void init_shopping_rects(bool scrollbar);

// For healing shops, other PCs might be able to buy something if
// the active PC can't
static bool start_shop_mode_other_pc(bool allow_empty = false, bool already_started = false) {
	// The shop might change the current PC multiple times, but we want to restore
	// it to the original active PC when shopping ends, so only store if we're
	// not yet storing
	if(store_cur_pc == -1)
		store_cur_pc = univ.cur_pc;

	// But I actually want to store the PC that's active now, so if no one can buy anything but
	// we want to leave an empty shop, we can leave the PC selection where it is.
	short pc_buying = univ.cur_pc;

	bool other_pc_can_buy = false;
	for(size_t i = 0; i < univ.party.size(); ++i){
		if(univ.party[i].main_status != eMainStatus::ABSENT){
			univ.cur_pc = i;
			if(start_shop_mode(active_shop_num,active_shop.getCostAdjust(),save_talk_str1,true,already_started)){
				other_pc_can_buy = true;
				break;
			}
		}
	}
	if(!other_pc_can_buy && allow_empty){
		univ.cur_pc = pc_buying;
		start_shop_mode(active_shop_num,active_shop.getCostAdjust(),save_talk_str1,false,already_started);
	}
	return other_pc_can_buy;
}

void show_choice_async(std::string file, std::vector<std::string> buttons,
	std::function<void(std::string)> onResult, cDialog* parent,
	std::function<void(cDialog&)> setup) {
	auto* dlg = new cDialog(*ResMgr::dialogs.get(file), parent);
	for(const std::string& id : buttons) {
		dlg->getControl(id).attachClickHandler([](cDialog& me, std::string clicked, eKeyMod) {
			me.setResult(clicked);
			me.toast(true);
			return true;
		});
	}
	if(setup) setup(*dlg);
	// The dialog deletes itself once its result callback has run.
	try {
		dlg->openAsync([dlg, onResult](cDialog& closed) {
			std::string result = closed.getResult<std::string>();
			if(onResult) onResult(result);
			delete dlg;
		});
	} catch(...) {
		delete dlg;
		throw;
	}
}

static void run_modern_shop();

bool start_shop_mode(short which,short cost_adj,std::string store_name, bool cancel_when_empty, bool already_started) {
	if(which < 0 || which >= univ.scenario.shops.size()) {
		showError("The scenario tried to place you in a nonexistent shop!");
		return false;
	}
	
	// This would be a place to hide the text box, if I add it.
	
	active_shop_num = which;
	active_shop = univ.scenario.shops[which];
	active_shop.setCostAdjust(cost_adj);
	active_shop.setName(store_name);
	
	// Check if the shop's stock has been reduced yet
	if(univ.party.store_limited_stock.find(active_shop_num) != univ.party.store_limited_stock.end()) {
		for(auto p : univ.party.store_limited_stock[active_shop_num]) {
			int which_item, quant_left;
			std::tie(which_item, quant_left) = p;
			if(which_item < 0 || which_item >= active_shop.size()) continue;
			cShopItem entry = active_shop.getItem(which_item);
			if(entry.quantity == 0) continue; // Just in case a stray entry accidentally gets put in for an infinite stock item (or an item was changed from finite to infinite)
			if(quant_left == 0)
				entry.type = eShopItemType::EMPTY;
			else if(entry.type == eShopItemType::OPT_ITEM)
				entry.quantity = quant_left + (entry.quantity / 1000) * 1000;
			else entry.quantity = quant_left;
			active_shop.replaceItem(which_item, entry);
		}
	}
	
	set_up_shop_array();
	if(shop_array.empty() && cancel_when_empty){
		return false;
	}

	if(!already_started)
		store_pre_shop_mode = overall_mode;
	overall_mode = MODE_SHOPPING;
	stat_screen_mode = MODE_SHOP;
	shop_sbar->setPosition(0);

	run_modern_shop();
	end_shop_mode();
	return true;
}

void end_shop_mode() {
	if(recording){
		record_action("end_shop_mode", "");
	}
	cancel_shop_talk_press();

	if(store_cur_pc >= 0){
		univ.cur_pc = store_cur_pc;
		store_cur_pc = -1;
	}

	rectangle dummy_rect = {0,0,0,0};
	
	// This would be a place to show the text box, if I add it (and if this is not an outdoor shop).
	
	shop_sbar->hide();
	done_btn->hide();
	if(store_pre_shop_mode == MODE_TALKING) {
		save_talk_str1 = "You conclude your business.";
		save_talk_str2 = "";
		can_save_talk = false;
	}else{
		help_btn->hide();
	}
	
	overall_mode = store_pre_shop_mode;
	if(overall_mode == MODE_TALK_TOWN)
		overall_mode = MODE_TOWN;
	if(overall_mode == MODE_TOWN) {
		center = univ.party.town_loc;
		update_explored(center);
	}
	stat_screen_mode = MODE_INVEN;
	put_item_screen(stat_window);
	put_pc_screen();
	// TODO: I suspect REFRESH_NONE will suffice here
	redraw_screen(REFRESH_TERRAIN | REFRESH_BAR);
	
	// If it was a random shop, we need to update the stored list of items so that bought items don't reappear
	if(active_shop.getType() == eShopType::RANDOM) {
		auto& this_shop = univ.party.magic_store_items[active_shop_num];
		this_shop.clear();
		for(int i = 0; i < active_shop.size(); i++) {
			cShopItem item = active_shop.getItem(i);
			if(item.type == eShopItemType::TREASURE || item.type == eShopItemType::CLASS || item.type == eShopItemType::OPT_ITEM)
				this_shop[i] = item.item;
		}
	}
	// We also need to save any limited stock
	for(int i = 0; i < active_shop.size(); i++) {
		cShopItem item = active_shop.getItem(i);
		if(item.quantity > 0) {
			// This means the stock is limited.
			int left = item.type == eShopItemType::EMPTY ? 0 : item.quantity;
			univ.party.store_limited_stock[active_shop_num][i] = left;
		}
	}
	init_inven_rects();
}

void handle_sale(int i) {
	if(recording){
		record_action("handle_sale", util::lexical_cast<std::string>(i));
	}
	cShopItem item = active_shop.getItem(i);
	cItem base_item = item.item;
	short cost = item.getCost(active_shop.getCostAdjust());
	rectangle dummy_rect = {0,0,0,0};
	
	switch(item.type) {
		case eShopItemType::EMPTY: break; // Invalid
		case eShopItemType::TREASURE: break; // Also invalid
		case eShopItemType::CLASS: break; // Also invalid
		case eShopItemType::OPT_ITEM: break; // Also invalid
		case eShopItemType::ITEM:
			switch(univ.current_pc().ok_to_buy(cost,base_item)) {
				case eBuyStatus::OK:
					play_sound(-38);
					take_gold(cost,true);
					univ.current_pc().give_item(base_item,true);
					// Magic shops have limited stock
					active_shop.takeOne(i);
					break;
				case eBuyStatus::NO_SPACE: ASB("Can't carry any more items."); break;
				case eBuyStatus::NEED_GOLD: ASB("Not enough cash."); break;
				case eBuyStatus::TOO_HEAVY: ASB("Item is too heavy."); break;
				case eBuyStatus::HAVE_LOTS:
					if(base_item.variety == eItemType::SPECIAL) ASB("You already own this.");
					else if(base_item.variety == eItemType::QUEST) ASB("You already completed this.");
					else ASB("You own too many of this.");
					break;
				// This should not happen:
				case eBuyStatus::DEAD:
					break;
			}
			break;
		case eShopItemType::ALCHEMY:
			if(univ.party.alchemy[base_item.item_level])
				ASB("You already know that recipe.");
			else if(!take_gold(cost,false))
				ASB("Not enough gold.");
			else {
				play_sound(8);
				ASB("You buy an alchemical recipe.");
				univ.party.alchemy[base_item.item_level] = true;
			}
			break;
		case eShopItemType::HEAL_WOUNDS: case eShopItemType::REMOVE_CURSE: case eShopItemType::CURE_DUMBFOUNDING:
		case eShopItemType::CURE_POISON: case eShopItemType::CURE_DISEASE: case eShopItemType::CURE_PARALYSIS:
		case eShopItemType::DESTONE: case eShopItemType::RAISE_DEAD: case eShopItemType::RESURRECT:
		case eShopItemType::CURE_ACID:
			if(!take_gold(cost,false))
				ASB("Not enough gold.");
			else {
				ASB("You pay the healer.");
				play_sound(68);
				switch(item.type) {
					case eShopItemType::HEAL_WOUNDS:
						univ.current_pc().cur_health = univ.current_pc().max_health;
						break;
					case eShopItemType::CURE_POISON:
						univ.current_pc().status[eStatus::POISON] = 0;
						break;
					case eShopItemType::CURE_DISEASE:
						univ.current_pc().status[eStatus::DISEASE] = 0;
						break;
					case eShopItemType::CURE_ACID:
						univ.current_pc().status[eStatus::ACID] = 0;
						break;
					case eShopItemType::CURE_PARALYSIS:
						univ.current_pc().status[eStatus::PARALYZED] = 0;
						break;
					case eShopItemType::REMOVE_CURSE:
						for(int i = 0; i < cPlayer::INVENTORY_SIZE; i++)
							if((univ.current_pc().equip[i]) &&
								(univ.current_pc().items[i].cursed))
								univ.current_pc().items[i].cursed = univ.current_pc().items[i].unsellable = false;
						break;
					case eShopItemType::DESTONE: case eShopItemType::RAISE_DEAD: case eShopItemType::RESURRECT:
						univ.current_pc().main_status = eMainStatus::ALIVE;
						break;
					case eShopItemType::CURE_DUMBFOUNDING:
						if(univ.current_pc().status[eStatus::DUMB] > 0)
							univ.current_pc().status[eStatus::DUMB] = 0;
						break;
					default: break; // Silence compiler warning
				}
			}
			break;
		case eShopItemType::MAGE_SPELL:
			if((base_item.item_level < 0) || (base_item.item_level > 61)) {
				beep();
				showError("The scenario tried to sell you an invalid mage spell!");
				break;
			}
			if(univ.current_pc().mage_spells[base_item.item_level])
				ASB("You already have this spell.");
			else if(!take_gold(cost,false))
				ASB("Not enough gold.");
			else {
				play_sound(25);
				ASB("You buy a spell.");
				univ.current_pc().mage_spells[base_item.item_level] = true;
				give_help(41,0);
			}
			break;
		case eShopItemType::PRIEST_SPELL:
			if((base_item.item_level < 0) || (base_item.item_level > 61)) {
				beep();
				showError("The scenario tried to sell you an invalid priest spell!");
				break;
			}
			if(univ.current_pc().priest_spells[base_item.item_level])
				ASB("You already have this spell.");
			else if(!take_gold(cost,false))
				ASB("Not enough gold.");
			else {
				play_sound(24);
				ASB("You buy a spell.");
				univ.current_pc().priest_spells[base_item.item_level] = true;
				give_help(41,0);
			}
			break;
		case eShopItemType::CALL_SPECIAL:
			if(univ.party.gold < cost)
				ASB("Not enough gold.");
			else {
				short s1;
				run_special(eSpecCtx::SHOPPING, eSpecCtxType::SCEN, base_item.item_level, {0,0}, &s1);
				if(s1 <= 0) {
					take_gold(cost,false);
					active_shop.takeOne(i);
				}
			}
			break;
		case eShopItemType::SKILL:
			if(base_item.item_level < 0 || base_item.item_level > 18) {
				beep();
				showError("The scenario tried to sell you an invalid skill!");
				break;
			}
			eSkill skill = eSkill(base_item.item_level);
			if(univ.current_pc().skills[skill] >= skill_max_level(skill))
				ASB("You're already an expert in this skill.");
			else if(!take_gold(cost, false))
				ASB("Not enough gold.");
			else {
				play_sound(7);
				ASB("You learn a little...");
				active_shop.takeOne(i);
				univ.current_pc().skills[skill]++;
			}
			break;
	}
	
	if(overall_mode != MODE_SHOPPING) {
		beep();
		ASB("Shop error 1. Report This!");
	}
	// Maybe that was the last of that item, so re-init the shop array just in case.
	set_up_shop_array();
	print_buf();
	put_pc_screen();
	put_item_screen(stat_window);
}

void handle_info_request(int what_picked) {
	if(recording){
		record_action("handle_info_request", util::lexical_cast<std::string>(what_picked));
	}
	cShopItem item = active_shop.getItem(what_picked);
	cItem base_item = item.item;
	
	switch(item.type) {
		case eShopItemType::EMPTY: break;
		case eShopItemType::TREASURE: break;
		case eShopItemType::CLASS: break;
		case eShopItemType::OPT_ITEM: break;
		case eShopItemType::ITEM:
			display_pc_item(6,0, base_item,0);
			break;
		case eShopItemType::ALCHEMY:
			// TODO: Create a dedicated dialog for alchemy info
			display_alchemy();
			break;
		case eShopItemType::MAGE_SPELL:
			display_spells(eSkill::MAGE_SPELLS,base_item.item_level,nullptr);
			break;
		case eShopItemType::PRIEST_SPELL:
			display_spells(eSkill::PRIEST_SPELLS,base_item.item_level,nullptr);
			break;
		case eShopItemType::SKILL:
			display_skills(eSkill(base_item.item_level), nullptr);
			break;
		case eShopItemType::HEAL_WOUNDS:
			cStrDlog("Select this option to restore the current PC to full health.", "", "Heal Wounds", 15, PIC_DLOG).show();
			break;
		case eShopItemType::REMOVE_CURSE:
			cStrDlog("Select this option to remove any curses on any items the PC is wearing.", "", "Remove Curse", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CURE_DUMBFOUNDING:
			cStrDlog("Select this option to restore the PC's mind from dumbfounding.", "", "Cure Dumbfounding", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CURE_POISON:
			cStrDlog("Select this option purge all poison from the current PC.", "", "Cure Poison", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CURE_DISEASE:
			cStrDlog("Select this option purge all disease from the current PC.", "", "Cure Disease", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CURE_ACID:
			cStrDlog("Select this option purge all acid from the current PC.", "", "Cure Acid", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CURE_PARALYSIS:
			cStrDlog("Select this option to cure the current PC's paralysis.", "", "Cure Paralysis", 15, PIC_DLOG).show();
			break;
		case eShopItemType::DESTONE:
			cStrDlog("Select this option to restore a PC that has been turned to stone.", "", "Destone", 15, PIC_DLOG).show();
			break;
		case eShopItemType::RAISE_DEAD:
			cStrDlog("Select this option to resurrect a PC.", "", "Raise Dead", 15, PIC_DLOG).show();
			break;
		case eShopItemType::RESURRECT:
			cStrDlog("Select this option to resurrect a PC that has been turned to dust.", "", "Resurrect", 15, PIC_DLOG).show();
			break;
		case eShopItemType::CALL_SPECIAL:
			cStrDlog(base_item.desc, "", base_item.full_name, base_item.graphic_num, PIC_ITEM).show();
			break;
	}
}

static std::string shop_entry_detail(const cShopItem& item) {
	cItem base = item.item;
	switch(item.type) {
		case eShopItemType::ITEM:
			base.ident = true;
			return base.interesting_string();
		case eShopItemType::ALCHEMY: {
			const cAlchemy& info = *(eAlchemy(base.item_level));
			if(info.ingred2 != eItemAbil::NONE)
				return item_ability_name(info.ingred1) + " & " + item_ability_name(info.ingred2);
			return item_ability_name(info.ingred1);
		}
		case eShopItemType::MAGE_SPELL:
		case eShopItemType::PRIEST_SPELL: {
			eSpell spell = cSpell::fromNum(item.type == eShopItemType::MAGE_SPELL
				? eSkill::MAGE_SPELLS : eSkill::PRIEST_SPELLS, base.item_level);
			return fmt::format("Level {}  SP {}", (*spell).level, (*spell).cost);
		}
		case eShopItemType::SKILL:
			return "Increase skill by 1";
		default:
			return "";
	}
}

static void run_modern_shop() {
	moddlg::cSpec spec;
	spec.id = "shop";
	spec.title = active_shop.getName();
	if(active_shop.getFace() >= 0)
		spec.pic = {static_cast<short>(active_shop.getFace()), static_cast<short>(PIC_TALK), true};
	spec.large = true;
	spec.list = true;
	spec.favourites = false;
	int selected = -1;

	auto refresh = [&](moddlg::cSpec& sp) {
		sp.entries.clear();
		sp.paragraphs.clear();
		switch(active_shop.getPrompt()) {
			case eShopPrompt::HEALING: sp.paragraphs.push_back("Healing for " + univ.current_pc().name); break;
			case eShopPrompt::MAGE: sp.paragraphs.push_back("Mage spells for " + univ.current_pc().name); break;
			case eShopPrompt::PRIEST: sp.paragraphs.push_back("Priest spells for " + univ.current_pc().name); break;
			case eShopPrompt::SPELLS: sp.paragraphs.push_back("Spells for " + univ.current_pc().name); break;
			case eShopPrompt::TRAINING: sp.paragraphs.push_back("Training for " + univ.current_pc().name); break;
			case eShopPrompt::ALCHEMY: sp.paragraphs.push_back("Buying alchemy"); break;
			default: sp.paragraphs.push_back("Shopping for " + univ.current_pc().name); break;
		}
		sp.paragraphs.push_back(fmt::format("Gold: {}", univ.party.gold));
		for(size_t pos = 0; pos < shop_array.size(); pos++) {
			int which = shop_array[pos];
			if(which < 0 || static_cast<size_t>(which) >= active_shop.size()) continue;
			cShopItem item = active_shop.getItem(which);
			if(item.type == eShopItemType::EMPTY) continue;
			moddlg::cEntry entry;
			entry.id = "shop" + std::to_string(which);
			entry.label = item.item.full_name.empty() ? "Item" : item.item.full_name;
			entry.detail = shop_entry_detail(item);
			entry.tag = std::to_string(item.getCost(active_shop.getCostAdjust())) + "g";
			entry.pic = item.item.graphic_num >= 10000
				? item.item.graphic_num - 10000 : item.item.graphic_num;
			entry.pic_type = item.item.graphic_num >= 10000 ? PIC_CUSTOM_ITEM : PIC_ITEM;
			sp.entries.push_back(std::move(entry));
		}
		if(sp.entries.empty())
			sp.paragraphs.push_back("There is nothing available to buy.");
		if(selected >= static_cast<int>(sp.entries.size())) selected = -1;
		sp.sel = selected;
	};

	auto chosen_item = [&](moddlg::cSpec& sp) -> int {
		if(selected < 0 || selected >= static_cast<int>(sp.entries.size())) return -1;
		const std::string& id = sp.entries[selected].id;
		if(id.rfind("shop", 0) != 0) return -1;
		return std::atoi(id.substr(4).c_str());
	};

	refresh(spec);
	moddlg::cBtn buy, info, done;
	buy.id = "buy"; buy.label = "Buy"; buy.role = moddlg::BTN_OK;
	info.id = "info"; info.label = "Info"; info.role = moddlg::BTN_NEUTRAL;
	done.id = "done"; done.label = "Done"; done.role = moddlg::BTN_CANCEL;
	spec.buttons = {done, info, buy};
	spec.default_btn = "buy";
	spec.escape_btn = "done";
	spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
	spec.on_entry_menu = [&](moddlg::cSpec&, int idx, bool) {
		selected = idx;
	};
	spec.on_button = [&](moddlg::cSpec& sp, const std::string& id, long) {
		if(id == "done") return false;
		int which = chosen_item(sp);
		if(id == "info") {
			if(which >= 0) handle_info_request(which);
			return true;
		}
		if(id == "buy") {
			if(which < 0) {
				sp.feedback = "Select an item first.";
				return true;
			}
			handle_sale(which);
			selected = -1;
			refresh(sp);
			return true;
		}
		return false;
	};
	moddlg::show(spec);
}

void set_up_shop_array() {
	shop_array.clear();
	for(int j = 0; j < active_shop.size(); j++) {
		cShopItem entry = active_shop.getItem(j);
		switch(entry.type) {
			case eShopItemType::ITEM:
			case eShopItemType::MAGE_SPELL:
			case eShopItemType::PRIEST_SPELL:
			case eShopItemType::ALCHEMY:
			case eShopItemType::SKILL:
				shop_array.push_back(j);
				break;
			case eShopItemType::HEAL_WOUNDS:
				if(univ.current_pc().cur_health < univ.current_pc().max_health)
					shop_array.push_back(j);
				break;
			case eShopItemType::CURE_POISON:
				if(univ.current_pc().status[eStatus::POISON] > 0)
					shop_array.push_back(j);
				break;
			case eShopItemType::CURE_DISEASE:
				if(univ.current_pc().status[eStatus::DISEASE] > 0)
					shop_array.push_back(j);
				break;
			case eShopItemType::CURE_ACID:
				if(univ.current_pc().status[eStatus::ACID] > 0)
					shop_array.push_back(j);
				break;
			case eShopItemType::CURE_PARALYSIS:
				if(univ.current_pc().status[eStatus::PARALYZED] > 0)
					shop_array.push_back(j);
				break;
			case eShopItemType::CURE_DUMBFOUNDING:
				if(univ.current_pc().status[eStatus::DUMB] > 0)
					shop_array.push_back(j);
				break;
			case eShopItemType::DESTONE:
				if(univ.current_pc().main_status == eMainStatus::STONE)
					shop_array.push_back(j);
				break;
			case eShopItemType::RAISE_DEAD:
				if(univ.current_pc().main_status == eMainStatus::DEAD)
					shop_array.push_back(j);
				break;
			case eShopItemType::RESURRECT:
				if(univ.current_pc().main_status == eMainStatus::DUST)
					shop_array.push_back(j);
				break;
			case eShopItemType::REMOVE_CURSE:
				for(int i = 0; i < cPlayer::INVENTORY_SIZE; i++) {
					if((univ.current_pc().equip[i]) && (univ.current_pc().items[i].cursed)) {
						shop_array.push_back(j);
						break;
					}
				}
				break;
			case eShopItemType::CALL_SPECIAL:
				if(PSD[entry.item.abil_strength][entry.item.abil_data.value])
					shop_array.push_back(j);
				break;
			case eShopItemType::OPT_ITEM:
				entry.quantity %= 1000;
				[[fallthrough]];
			case eShopItemType::TREASURE:
			case eShopItemType::CLASS:
				entry.type = eShopItemType::ITEM;
				entry.item = univ.party.magic_store_items[active_shop_num][j];
				if(entry.item.variety == eItemType::NO_ITEM)
					entry.type = eShopItemType::EMPTY;
				else shop_array.push_back(j);
				entry.quantity = 1;
				active_shop.replaceItem(j, entry);
				break;
			case eShopItemType::EMPTY:
				break;
		}
	}
	if(shop_array.size() < 8) {
		shop_sbar->setMaximum(0);
	} else {
		shop_sbar->setMaximum(shop_array.size() - 8);
	}
}

static ImVec4 talk_button_colour(const std::string& word) {
	if(word == "Buy") return ImVec4(54 / 255.0f, 132 / 255.0f, 82 / 255.0f, 1.0f);
	if(word == "Sell") return ImVec4(146 / 255.0f, 112 / 255.0f, 48 / 255.0f, 1.0f);
	if(word == "Done") return ImVec4(146 / 255.0f, 52 / 255.0f, 58 / 255.0f, 1.0f);
	if(word == "Go Back") return ImVec4(74 / 255.0f, 80 / 255.0f, 98 / 255.0f, 1.0f);
	if(word == "Record") return ImVec4(94 / 255.0f, 72 / 255.0f, 132 / 255.0f, 1.0f);
	if(word == "Ask About...") return ImVec4(46 / 255.0f, 112 / 255.0f, 122 / 255.0f, 1.0f);
	return ImVec4(48 / 255.0f, 78 / 255.0f, 128 / 255.0f, 1.0f);
}

static std::vector<std::string> current_talk_keywords() {
	std::vector<std::string> words;
	if(talk_end_forced) return words;
	std::string str = save_talk_str1 + " |" + save_talk_str2 + " ";
	int wordStart = 0, wordEnd = 0;
	for(size_t i = 0; i < str.length(); i++) {
		char c = str[i];
		if(isalpha(c) || c == '-' || c == '\'') {
			if(wordStart <= wordEnd) wordStart = i;
		} else if(wordEnd <= wordStart) {
			wordEnd = i;
			std::string word = str.substr(wordStart, wordEnd - wordStart);
			if(scan_for_response(word.c_str()) >= 0
				&& std::find(words.begin(), words.end(), word) == words.end())
				words.push_back(word);
		}
	}
	return words;
}

static void run_modern_talk() {
	moddlg::cSpec spec;
	std::string display_name = title_string;
	if(!display_name.empty() && display_name.back() == ':')
		display_name.pop_back();
	spec.id = "talk";
	spec.title = display_name;
	spec.fullscreen = true;
	spec.list = true;
	spec.favourites = false;

	std::string question;
	bool focus_input = true;
	size_t last_log_count = 0;

	auto submit_question = [&](std::string text) {
		std::string lower = text;
		std::transform(lower.begin(), lower.end(), lower.begin(),
			[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		if(lower.rfind("name", 0) == 0) handle_talk_node(TALK_NAME);
		else if(lower.rfind("look", 0) == 0) handle_talk_node(TALK_LOOK);
		else if(lower.rfind("job", 0) == 0 || lower.rfind("work", 0) == 0) handle_talk_node(TALK_JOB);
		else if(lower.rfind("bye", 0) == 0) handle_talk_node(TALK_DONE);
		else if(lower.rfind("buy", 0) == 0) handle_talk_node(TALK_BUY);
		else if(lower.rfind("sell", 0) == 0) handle_talk_node(TALK_SELL);
		else {
			int node = scan_for_response(text.c_str());
			handle_talk_node(node >= 0 ? node : TALK_DUNNO);
		}
		question.clear();
		focus_input = true;
	};

	float line_x = -1.0f;
	auto flow_button = [&](const std::string& label, ImVec4 colour,
		const std::function<void()>& action) {
		const ImGuiStyle& st = ImGui::GetStyle();
		float w = ImGui::CalcTextSize(label.c_str()).x + st.FramePadding.x * 2.0f;
		float left = ImGui::GetCursorScreenPos().x;
		float right = left + ImGui::GetContentRegionAvail().x;
		if(line_x < left) line_x = left;
		if(line_x + w > right && line_x > left) {
			ImGui::NewLine();
			line_x = ImGui::GetCursorScreenPos().x;
		} else if(line_x > left) {
			ImGui::SameLine();
		}
		ImGui::PushStyleColor(ImGuiCol_Button, colour);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
			ImVec4(std::min(1.0f, colour.x + 0.12f), std::min(1.0f, colour.y + 0.12f),
				std::min(1.0f, colour.z + 0.12f), 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive,
			ImVec4(colour.x * 0.8f, colour.y * 0.8f, colour.z * 0.8f, 1.0f));
		if(ImGui::Button(label.c_str())) action();
		ImGui::PopStyleColor(3);
		line_x += w + st.ItemSpacing.x;
	};

	spec.on_draw = [&](moddlg::cSpec& sp) {
		const float sf = ImGui::GetFontSize() / 16.0f;
		const ImGuiStyle& st = ImGui::GetStyle();

		// Build the dynamic choices first so the log can claim all remaining
		// vertical space. Keywords from the newest response join the normal
		// choices (no separate "Ask about" row).
		std::vector<word_rect_t> choices;
		if(!talk_end_forced) {
			static const std::pair<const char*, int> normal[] = {
				{"Look", TALK_LOOK}, {"Name", TALK_NAME}, {"Job", TALK_JOB},
				{"Buy", TALK_BUY}, {"Sell", TALK_SELL},
			};
			for(const auto& item : normal) {
				word_rect_t choice(item.first, rectangle{});
				choice.node = item.second;
				choice.on = PRESET_WORD_ON;
				choices.push_back(choice);
			}
		}
		for(const std::string& word : current_talk_keywords()) {
			word_rect_t choice(word, rectangle{});
			choice.node = scan_for_response(word.c_str());
			choice.on = CUSTOM_WORD_ON;
			choices.push_back(choice);
		}
		float choice_row_h = ImGui::GetFrameHeightWithSpacing();
		float choice_avail = ImGui::GetContentRegionAvail().x;
		float used_x = 0.0f;
		int choice_rows = 0;
		for(const word_rect_t& word : choices) {
			float w = ImGui::CalcTextSize(word.word.c_str()).x + st.FramePadding.x * 2.0f;
			if(used_x > 0.0f && used_x + w > choice_avail) {
				choice_rows++;
				used_x = 0.0f;
			}
			used_x += w + st.ItemSpacing.x;
		}
		if(!choices.empty()) choice_rows++;
		float bottom_h = ImGui::GetFrameHeightWithSpacing()
			+ choice_rows * choice_row_h + 12.0f * sf;
		float body_h = std::max(150.0f * sf,
			ImGui::GetContentRegionAvail().y - bottom_h);
		float portrait_w = std::min(210.0f * sf,
			std::max(110.0f, ImGui::GetContentRegionAvail().x * 0.26f));
		short pic_num = store_talk_face_pic;
		short pic_type = PIC_TALK;
		short face_to_draw = univ.scenario.scen_monsters[store_monst_type].default_facial_pic;
		if(store_talk_face_pic >= -1) face_to_draw = store_talk_face_pic;
		if(store_talk_face_pic >= 1000) {
			pic_num = store_talk_face_pic;
			pic_type = PIC_CUSTOM_TALK;
		} else if(face_to_draw == NO_PIC) {
			pic_num = get_monst_picnum(store_monst_type);
			pic_type = get_monst_pictype(store_monst_type);
		} else {
			pic_num = face_to_draw;
			pic_type = PIC_TALK;
		}

		ImGui::BeginChild("##talkface", ImVec2(portrait_w, body_h), ImGuiChildFlags_Borders);
		{
			ImVec2 start = ImGui::GetCursorScreenPos();
			float box = std::max(64.0f, std::min(portrait_w - 16.0f * sf,
				body_h - (60.0f * sf)));
			float px = start.x + (ImGui::GetContentRegionAvail().x - box) * 0.5f;
			moddlg::draw_pict_at(pic_num, pic_type, px, start.y + 8.0f * sf, box, box);
			ImGui::Dummy(ImVec2(portrait_w, box + 16.0f * sf));
			ImGui::SetCursorPosX(st.WindowPadding.x);
			ImGui::PushTextWrapPos(0.0f);
			ImGui::PushFont(nullptr, st.FontSizeBase * 1.5f);
			ImGui::TextDisabled("%s", display_name.c_str());
			ImGui::PopFont();
			ImGui::PopTextWrapPos();
		}
		ImGui::EndChild();
		ImGui::SameLine();
		ImGui::BeginChild("##talkright", ImVec2(0, body_h), ImGuiChildFlags_Borders);
		{
			// Record the current (newest) message.
			float icon = 26.0f * sf;
			ImGui::SetCursorPosX(ImGui::GetCursorPosX()
				+ ImGui::GetContentRegionAvail().x - icon);
			ImVec2 p = ImGui::GetCursorScreenPos();
			ImGui::InvisibleButton("##record", ImVec2(icon, icon));
			if(ImGui::IsItemHovered()) ImGui::SetTooltip("Record this message");
			if(ImGui::IsItemClicked())
				sp.post_frame = [] { handle_talk_node(TALK_RECORD); };
			ImGui::GetWindowDrawList()->AddCircleFilled(
				ImVec2(p.x + icon * 0.5f, p.y + icon * 0.5f),
				icon * 0.34f, IM_COL32(220, 70, 70, 255));

			ImGui::BeginChild("##talklog", ImVec2(0, 0), ImGuiChildFlags_Borders);
			ImGui::PushFont(nullptr, st.FontSizeBase * 1.25f);
			ImGui::PushTextWrapPos(0.0f);
			for(const dialog_history_t& entry : dialog_history) {
				std::string line1 = entry.text.first, line2 = entry.text.second;
				if(line1.empty() && line2.empty()) continue;
				for(char& c : line1) if(c == '|') c = '\n';
				for(char& c : line2) if(c == '|') c = '\n';
				if(!line1.empty()) ImGui::TextWrapped("%s", line1.c_str());
				if(!line2.empty()) ImGui::TextWrapped("%s", line2.c_str());
				ImGui::Spacing();
			}
			ImGui::PopTextWrapPos();
			ImGui::PopFont();
			if(dialog_history.size() != last_log_count) {
				last_log_count = dialog_history.size();
				ImGui::SetScrollHereY(1.0f);
			}
			ImGui::EndChild();
		}
		ImGui::EndChild();

		line_x = -1.0f;
		for(const word_rect_t& word : choices) {
			ImVec4 colour = word.on == CUSTOM_WORD_ON
				? ImVec4(116 / 255.0f, 92 / 255.0f, 42 / 255.0f, 1.0f)
				: talk_button_colour(word.word);
			flow_button(word.word, colour, [&, w = word]() {
				sp.post_frame = [&, w]() {
					if(w.on == CUSTOM_WORD_ON) {
						question = w.word;
						submit_question(w.word);
					} else {
						handle_talk_node(w.node);
						focus_input = true;
					}
					if(overall_mode != MODE_TALKING) sp.close_now = true;
				};
			});
		}
		ImGui::Separator();

		std::vector<char> buf(question.begin(), question.end());
		buf.push_back('\0');
		buf.resize(512, '\0');
		if(focus_input) {
			ImGui::SetKeyboardFocusHere();
			focus_input = false;
		}
		ImGui::SetNextItemWidth(-120.0f * sf);
		bool enter = ImGui::InputTextWithHint("##talkinput", "Type a question...",
			buf.data(), buf.size(), ImGuiInputTextFlags_EnterReturnsTrue);
		bool input_active = ImGui::IsItemActive();
		question.assign(buf.data());
		ImGui::SameLine();
		bool enter_outside = !input_active
			&& (ImGui::IsKeyPressed(ImGuiKey_Enter, false)
				|| ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
		if(ImGui::Button("Ask", ImVec2(100.0f * sf, 0)) || enter || enter_outside) {
			std::string asked = question;
			sp.post_frame = [&, asked]() {
				submit_question(asked);
				if(overall_mode != MODE_TALKING) sp.close_now = true;
			};
		}
	};
	moddlg::cBtn done;
	done.id = "done";
	done.label = "Leave";
	done.role = moddlg::BTN_OK;
	spec.buttons = {done};
	spec.default_btn.clear();
	spec.escape_btn = "done";
	spec.allow_replay_end = true;
	spec.on_alias = [&](moddlg::cSpec&, const std::string& id, long) -> bool {
		if(id == "okay") {
			submit_question(question);
			return true;
		}
		if(id == "cancel") return true;
		return false;
	};
	spec.on_replay_action = [&](moddlg::cSpec&, const std::string& type,
		xml::Element& action) -> bool {
		if(type == "click_talk_rect") {
			word_rect_t word = word_rect_from_action(action);
			if(word.node == TALK_ASK || word.word == "Ask About...") {
				focus_input = true;
			} else if(word.on == PRESET_WORD_ON) {
				handle_talk_node(word.node);
				focus_input = true;
			} else {
				question = word.word;
				submit_question(word.word);
			}
			return true;
		}
		return false;
	};
	spec.on_button = [](moddlg::cSpec&, const std::string& id, long) {
		if(id == "done") end_talk_mode();
		return false;
	};
	moddlg::show(spec);
}

void start_talk_mode(short m_num,short personality,mon_num_t monst_type,short store_face_pic) {
	dialog_history.clear();
	store_personality = personality;

	store_monst_type = monst_type;
	store_m_num = m_num;
	store_talk_face_pic = store_face_pic; ////

	// Set the current town for talk strings
	size_t talk_stride = univ.scenario.towns[univ.party.town_num]->talking.stride();
	univ.town.prep_talk(personality / talk_stride);

	// Dredge up critter's name
	title_string = std::string(univ.town.cur_talk().people[personality % talk_stride].title) + ":";

	store_pre_talk_mode = overall_mode;
	overall_mode = MODE_TALKING;
	talk_end_forced = false;

	can_save_talk = true;
	
	stat_screen_mode = MODE_SHOP;
	current_talk_node = TALK_LOOK;
	
	// Bring up and place first strings.
	save_talk_str1 = univ.town.cur_talk().people[personality % talk_stride].look;
	save_talk_str2 = "";
	
	dialog_history.push_back({true, false, -1, {save_talk_str1, save_talk_str2}});
	
	put_item_screen(stat_window);
	give_help(5,6);

	if(composited_dialogs()) {
		modern_talk_active = true;
		run_modern_talk();
		modern_talk_active = false;
	}
}

void end_talk_mode() {
	cancel_shop_talk_press();
	// This would be where to hide the text box, if I add it.
	overall_mode = store_pre_talk_mode;
	if(overall_mode == MODE_TALK_TOWN)
		overall_mode = MODE_TOWN;
	if(overall_mode == MODE_TOWN) {
		center = univ.party.town_loc;
		update_explored(center);
	}
	stat_screen_mode = MODE_INVEN;
	put_item_screen(stat_window);
	put_pc_screen();
	// TODO: I suspect REFRESH_NONE will suffice here
	redraw_screen(REFRESH_TERRAIN | REFRESH_BAR);
	init_inven_rects();
}

static void fill_job_bank(cDialog& me, job_bank_t& bank, std::string) {
	// TODO: Maybe customize the icon?
	// TODO: Allow custom title?
	me["day"].setTextToNum(univ.party.calc_day());
	for(int i = 0; i < 4; i++) {
		std::string id = std::to_string(i + 1);
		if(bank.jobs[i] >= 0 && bank.jobs[i] < univ.scenario.quests.size()) {
			cQuest& quest = univ.scenario.quests[bank.jobs[i]];
			std::vector<std::string> lines{quest.descr};
			if(quest.deadline > 0) {
				if(quest.deadline_is_relative)
					lines.push_back(fmt::format("Must be completed in {} days.", quest.deadline));
				else lines.push_back(fmt::format("Must be completed by day {}.", quest.deadline));
			}
			lines.push_back(fmt::format("Pay is {} gold.", quest.gold));
			me["take" + id].show();
			me["job" + id].setText(fmt::format("{}", fmt::join(lines, " ")));
		} else {
			me["take" + id].hide();
			me["job" + id].setText("");
		}
	}
}

static void show_job_bank(int which_bank, std::string title) {
	if(composited_dialogs()) {
		if(which_bank >= static_cast<int>(univ.party.job_banks.size()))
			univ.party.job_banks.resize(which_bank + 1);
		if(!univ.party.job_banks[which_bank].inited)
			univ.generate_job_bank(which_bank, univ.party.job_banks[which_bank]);

		moddlg::cSpec spec;
		spec.id = "job-bank";
		spec.title = title.empty() ? "Job Board" : title;
		spec.pic = {3, static_cast<short>(PIC_DLOG), true};
		spec.list = true;
		spec.favourites = false;
		short selected = -1;

		auto take_job = [which_bank](int which) {
			job_bank_t& bank = univ.party.job_banks[which_bank];
			if(which < 0 || which >= 4) return false;
			if(bank.jobs[which] < 0) return false;
			univ.party.active_quests[bank.jobs[which]] = cJob(univ.party.calc_day(), store_personality);
			if(bank.jobs[4] >= 0) std::swap(bank.jobs[which], bank.jobs[4]);
			else if(bank.jobs[5] >= 0) std::swap(bank.jobs[which], bank.jobs[5]);
			else bank.jobs[which] = -1;
			return true;
		};

		auto refresh = [&spec, &selected, which_bank]() {
			spec.entries.clear();
			spec.paragraphs.clear();
			spec.paragraphs.push_back(fmt::format("Current day: {}", univ.party.calc_day()));
			job_bank_t& bank = univ.party.job_banks[which_bank];
			int anger = bank.anger;
			if(anger >= 0 && anger < 10) spec.paragraphs.push_back("Dispatcher is neutral towards you.");
			else if(anger >= 10 && anger < 20) spec.paragraphs.push_back("Dispatcher is a little annoyed at you.");
			else if(anger >= 20 && anger < 35) spec.paragraphs.push_back("Dispatcher is annoyed at you.");
			else spec.paragraphs.push_back("Dispatcher is rather angry at you.");

			for(int i = 0; i < 4; i++) {
				if(bank.jobs[i] < 0 || bank.jobs[i] >= static_cast<int>(univ.scenario.quests.size())) continue;
				const cQuest& quest = univ.scenario.quests[bank.jobs[i]];
				moddlg::cEntry entry;
				entry.id = "job" + std::to_string(i + 1);
				entry.label = quest.name.empty() ? fmt::format("Job {}", i + 1) : quest.name;
				entry.detail = quest.descr;
				if(quest.deadline > 0) {
					entry.detail += quest.deadline_is_relative
						? fmt::format(" Must be completed in {} days.", quest.deadline)
						: fmt::format(" Must be completed by day {}.", quest.deadline);
				}
				entry.tag = fmt::format("{} gold", quest.gold);
				spec.entries.push_back(std::move(entry));
			}
			if(selected >= static_cast<int>(spec.entries.size())) selected = -1;
			spec.sel = selected;
		};
		refresh();

		spec.buttons = {mk_neutral("take", "Take Job"), mk_ok("done", "Done")};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
		spec.on_button = [&selected, &take_job, &refresh](moddlg::cSpec& sp, const std::string& id, long) {
			if(id != "take") return false;
			if(selected < 0 || selected >= static_cast<int>(sp.entries.size())) {
				sp.feedback = "Select a job first.";
				return true;
			}
			// Entries skip empty board slots, so map the selected row back to
			// its board slot instead of treating the row index as the slot.
			int bank_slot = -1;
			const std::string& entry_id = sp.entries[selected].id;
			if(entry_id.rfind("job", 0) == 0)
				bank_slot = std::atoi(entry_id.substr(3).c_str()) - 1;
			if(!take_job(bank_slot)) {
				sp.feedback = "That job is no longer available.";
				return true;
			}
			sp.feedback = "Job accepted.";
			selected = -1;
			refresh();
			return true;
		};
		spec.on_alias = [&selected, &take_job, &refresh](moddlg::cSpec& sp, const std::string& id, long) -> bool {
			if(id.rfind("take", 0) == 0) {
				int which = id[4] - '1';
				take_job(which);
				sp.feedback = "Job accepted.";
				selected = -1;
				refresh();
				return true;
			}
			return false;
		};
		moddlg::show(spec);
		return;
	}
	cDialog job_dlg(*ResMgr::dialogs.get("job-bank"));
	job_dlg.attachClickHandlers([&](cDialog& me, std::string hit, eKeyMod) -> bool {
		int which = hit[4] - '1';
		me["prompt"].setText("Job accepted.");
		job_bank_t& bank = univ.party.job_banks[which_bank];
		univ.party.active_quests[bank.jobs[which]] = cJob(univ.party.calc_day(), store_personality);
		// Now, if there are spare jobs available, fill in. Otherwise, clear space.
		if(bank.jobs[4] >= 0)
			std::swap(bank.jobs[which], bank.jobs[4]);
		else if(bank.jobs[5] >= 0)
			std::swap(bank.jobs[which], bank.jobs[5]);
		fill_job_bank(me, bank, title);
		return true;
	}, {"take1", "take2", "take3", "take4"});
	job_dlg["done"].attachClickHandler(std::bind(&cDialog::toast, &job_dlg, false));
	
	if(which_bank >= univ.party.job_banks.size())
		univ.party.job_banks.resize(which_bank + 1);
	if(!univ.party.job_banks[which_bank].inited)
		univ.generate_job_bank(which_bank, univ.party.job_banks[which_bank]);
	fill_job_bank(job_dlg, univ.party.job_banks[which_bank], title);
	
	int anger = univ.party.job_banks[which_bank].anger;
	if(anger >= 0 && anger < 10) {
		job_dlg["prompt"].setText("Dispatcher is neutral towards you.");
	} else if(anger >= 10 && anger < 20) {
		job_dlg["prompt"].setText("Dispatcher is a little annoyed at you.");
	} else if(anger >= 20 && anger < 35) {
		job_dlg["prompt"].setText("Dispatcher is annoyed at you.");
	} else job_dlg["prompt"].setText("Dispatcher is rather angry at you.");
	
	job_dlg.run();
}

static int talk_sell_value(const cItem& item) {
	int value = item.charges > 0 ? item.charges * item.value : item.value;
	return value / 2;
}

static bool talk_item_sellable(const cItem& item, bool equipped, int mode) {
	if(item.variety == eItemType::NO_ITEM || equipped || !item.ident || item.unsellable)
		return false;
	if(talk_sell_value(item) <= 0) return false;
	if(mode == MODE_SELL_WEAP) return (*item.variety).is_weapon;
	if(mode == MODE_SELL_ARMOR) return (*item.variety).is_armour;
	return true;
}

static int item_service_cost(const cItem& item, int mode) {
	if(mode == MODE_ENCHANT)
		return (*eEnchant(shop_identify_cost)).adjust_value(item.value);
	return shop_identify_cost;
}

static bool item_service_eligible(const cItem& item, int mode) {
	if(item.variety == eItemType::NO_ITEM) return false;
	if(mode == MODE_IDENTIFY)
		return !item.ident;
	if(mode == MODE_RECHARGE)
		return item.rechargeable
			&& (shop_recharge_limit == 0 || item.charges < item.max_charges / shop_recharge_limit)
			&& item.can_use();
	if(mode == MODE_ENCHANT)
		return (item.variety == eItemType::ONE_HANDED || item.variety == eItemType::TWO_HANDED)
			&& item.ident && item.ability == eItemAbil::NONE && !item.magic;
	return false;
}

void run_modern_item_service(int mode) {
	moddlg::cSpec spec;
	spec.id = "item-service";
	spec.title = mode == MODE_IDENTIFY ? "Identify Items"
		: (mode == MODE_RECHARGE ? "Recharge Items" : "Enchant Weapons");
	spec.large = true;
	spec.list = true;
	spec.favourites = false;
	int selected = -1;

	auto refresh = [&](moddlg::cSpec& sp) {
		sp.entries.clear();
		sp.paragraphs.clear();
		cPlayer& pc = univ.current_pc();
		std::string cost_text = mode == MODE_ENCHANT
			? "Cost depends on the item's value."
			: fmt::format("Cost: {} gold per item.", shop_identify_cost);
		sp.paragraphs.push_back(fmt::format("Gold: {}   Using: {}", univ.party.gold, pc.name));
		sp.paragraphs.push_back(cost_text);
		for(size_t slot = 0; slot < pc.items.size(); slot++) {
			const cItem& item = pc.items[slot];
			if(!item_service_eligible(item, mode)) continue;
			moddlg::cEntry entry;
			entry.id = "slot" + std::to_string(slot);
			entry.label = item.name.empty() ? item.full_name : item.name;
			if(mode == MODE_RECHARGE)
				entry.detail = fmt::format("Charges {}/{}", item.charges, item.max_charges);
			else if(mode == MODE_ENCHANT)
				entry.detail = fmt::format("Enchantment: {}", (*eEnchant(shop_identify_cost)).suffix);
			else
				entry.detail = "Unidentified";
			entry.tag = std::to_string(item_service_cost(item, mode)) + "g";
			entry.pic = item.graphic_num >= 10000 ? item.graphic_num - 10000 : item.graphic_num;
			entry.pic_type = item.graphic_num >= 10000 ? PIC_CUSTOM_ITEM : PIC_ITEM;
			sp.entries.push_back(std::move(entry));
		}
		if(sp.entries.empty())
			sp.paragraphs.push_back("You have nothing suitable for this service.");
		if(selected >= static_cast<int>(sp.entries.size())) selected = -1;
		sp.sel = selected;
	};

	auto chosen_slot = [&](moddlg::cSpec& sp) -> int {
		if(selected < 0 || selected >= static_cast<int>(sp.entries.size())) return -1;
		const std::string& id = sp.entries[selected].id;
		if(id.rfind("slot", 0) != 0) return -1;
		return std::atoi(id.substr(4).c_str());
	};

	refresh(spec);
	moddlg::cBtn use, info, done;
	use.id = "use"; use.label = mode == MODE_ENCHANT ? "Enchant" : "Apply"; use.role = moddlg::BTN_OK;
	info.id = "info"; info.label = "Info"; info.role = moddlg::BTN_NEUTRAL;
	done.id = "done"; done.label = "Done"; done.role = moddlg::BTN_CANCEL;
	spec.buttons = {done, info, use};
	spec.default_btn = "use";
	spec.escape_btn = "done";
	spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
	spec.on_entry_menu = [&](moddlg::cSpec& sp, int idx, bool) {
		selected = idx;
		int slot = chosen_slot(sp);
		if(slot >= 0) display_pc_item(static_cast<short>(univ.cur_pc), static_cast<short>(slot),
			univ.current_pc().items[slot], nullptr);
	};
	spec.on_button = [&](moddlg::cSpec& sp, const std::string& id, long) {
		if(id == "done") return false;
		int slot = chosen_slot(sp);
		if(id == "info") {
			if(slot >= 0) display_pc_item(static_cast<short>(univ.cur_pc), static_cast<short>(slot),
				univ.current_pc().items[slot], nullptr);
			return true;
		}
		if(id == "use") {
			if(slot < 0) {
				sp.feedback = "Select an item first.";
				return true;
			}
			cPlayer& pc = univ.current_pc();
			cItem& item = pc.items[slot];
			if(!item_service_eligible(item, mode)) {
				sp.feedback = "That item can no longer be serviced.";
				refresh(sp);
				return true;
			}
			int cost = item_service_cost(item, mode);
			if(recording)
				record_action("handle_item_shop_action", std::to_string(slot));
			if(mode == MODE_IDENTIFY) {
				if(!take_gold(cost, false))
					ASB("Identify: You don't have the gold.");
				else {
					play_sound(68);
					ASB("Your item is identified.");
					item.ident = true;
					pc.combine_things();
				}
			} else if(mode == MODE_RECHARGE) {
				if(!take_gold(cost, false))
					ASB("Recharge: You don't have the gold.");
				else {
					bool melted = false;
					if(shop_identify_cost == 0) {
						static const short melt_chance[] = {0, 1, 1, 1, 3, 3, 5, 15, 30, 50, 80};
						static const short n_melt = std::distance(std::begin(melt_chance), std::end(melt_chance));
						int i = round(double(item.charges * (n_melt - 1))) / item.max_charges;
						i = minmax(0, n_melt - 1, i);
						if(get_ran(1, 1, 100) < melt_chance[i]) {
							play_sound(41);
							ASB("Your item melted!");
							pc.take_item(slot);
							melted = true;
						}
					}
					if(!melted) {
						play_sound(68);
						ASB("Your item is recharged.");
						item.charges += shop_recharge_amount;
					}
				}
			} else if(mode == MODE_ENCHANT) {
				if(!take_gold(cost, false))
					ASB("Enchant: You don't have the gold.");
				else {
					play_sound(51);
					ASB("Your item is now enchanted.");
					item.enchant_weapon(eEnchant(shop_identify_cost));
				}
			}
			selected = -1;
			refresh(sp);
			return true;
		}
		return false;
	};
	moddlg::show(spec);
}

static void run_modern_sell(int mode) {
	moddlg::cSpec spec;
	spec.id = "sell";
	spec.title = mode == MODE_SELL_WEAP ? "Sell Weapons"
		: (mode == MODE_SELL_ARMOR ? "Sell Armour" : "Sell Items");
	spec.large = true;
	spec.list = true;
	spec.favourites = false;
	int selected = -1;

	auto refresh = [&](moddlg::cSpec& sp) {
		sp.entries.clear();
		sp.paragraphs.clear();
		cPlayer& pc = univ.current_pc();
		sp.paragraphs.push_back(fmt::format("Gold: {}   Selling from: {}", univ.party.gold, pc.name));
		for(size_t slot = 0; slot < pc.items.size(); slot++) {
			const cItem& item = pc.items[slot];
			if(!talk_item_sellable(item, pc.equip[slot], mode)) continue;
			moddlg::cEntry entry;
			entry.id = "slot" + std::to_string(slot);
			entry.label = item.full_name.empty() ? item.name : item.full_name;
			entry.detail = item.interesting_string();
			entry.tag = std::to_string(talk_sell_value(item)) + "g";
			entry.pic = item.graphic_num >= 10000 ? item.graphic_num - 10000 : item.graphic_num;
			entry.pic_type = item.graphic_num >= 10000 ? PIC_CUSTOM_ITEM : PIC_ITEM;
			sp.entries.push_back(std::move(entry));
		}
		if(sp.entries.empty())
			sp.paragraphs.push_back("You have nothing suitable to sell.");
		if(selected >= static_cast<int>(sp.entries.size())) selected = -1;
		sp.sel = selected;
	};

	auto chosen_slot = [&](moddlg::cSpec& sp) -> int {
		if(selected < 0 || selected >= static_cast<int>(sp.entries.size())) return -1;
		const std::string& id = sp.entries[selected].id;
		if(id.rfind("slot", 0) != 0) return -1;
		return std::atoi(id.substr(4).c_str());
	};

	refresh(spec);
	moddlg::cBtn sell, info, done;
	sell.id = "sell"; sell.label = "Sell"; sell.role = moddlg::BTN_OK;
	info.id = "info"; info.label = "Info"; info.role = moddlg::BTN_NEUTRAL;
	done.id = "done"; done.label = "Done"; done.role = moddlg::BTN_CANCEL;
	spec.buttons = {done, info, sell};
	spec.default_btn = "sell";
	spec.escape_btn = "done";
	spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
	spec.on_entry_menu = [&](moddlg::cSpec& sp, int idx, bool) {
		selected = idx;
		int slot = chosen_slot(sp);
		if(slot >= 0) display_pc_item(static_cast<short>(univ.cur_pc), static_cast<short>(slot),
			univ.current_pc().items[slot], nullptr);
	};
	spec.on_button = [&](moddlg::cSpec& sp, const std::string& id, long) {
		if(id == "done") return false;
		int slot = chosen_slot(sp);
		if(id == "info") {
			if(slot >= 0) display_pc_item(static_cast<short>(univ.cur_pc), static_cast<short>(slot),
				univ.current_pc().items[slot], nullptr);
			return true;
		}
		if(id == "sell") {
			if(slot < 0) {
				sp.feedback = "Select an item first.";
				return true;
			}
			cPlayer& pc = univ.current_pc();
			int value = talk_sell_value(pc.items[slot]);
			if(value > 0) {
				if(recording)
					record_action("handle_item_shop_action", std::to_string(slot));
				univ.party.gold += value;
				play_sound(-39);
				ASB("You sell your item.");
				pc.take_item(slot);
			}
			selected = -1;
			refresh(sp);
			return true;
		}
		return false;
	};
	moddlg::show(spec);
}

void handle_talk_node(int which_talk_entry, bool is_redo) {
	if(which_talk_entry == TALK_DUNNO)
		return;

	short get_pc,s1 = -1,s2 = -1;
	char asked[4];
	
	short a,b,c,d;
	eTalkNode ttype;
	
	switch(which_talk_entry) {
		case TALK_DUNNO:
		SPECIAL_DUNNO:
			save_talk_str1 = univ.town.cur_talk().people[store_personality % univ.town.cur_talk().stride()].dunno;
			save_talk_str2 = "";
			if(save_talk_str1.length() < 2) save_talk_str1 = "You get no response.";
			goto FINISH_TALK_NODE;
		case TALK_BUSINESS: // This one only reachable via "go back".
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case TALK_LOOK:
		SPECIAL_LOOK:
			save_talk_str1 = univ.town.cur_talk().people[store_personality % univ.town.cur_talk().stride()].look;
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case TALK_NAME:
		SPECIAL_NAME:
			save_talk_str1 = univ.town.cur_talk().people[store_personality % univ.town.cur_talk().stride()].name;
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case TALK_JOB:
		SPECIAL_JOB:
			save_talk_str1 = univ.town.cur_talk().people[store_personality % univ.town.cur_talk().stride()].job;
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case TALK_BUY:
		SPECIAL_BUY:
			which_talk_entry = scan_for_response("purc");
			if(which_talk_entry < 0) which_talk_entry = scan_for_response("sale");
			if(which_talk_entry < 0) which_talk_entry = scan_for_response("heal");
			if(which_talk_entry < 0) which_talk_entry = scan_for_response("iden");
			if(which_talk_entry < 0) which_talk_entry = scan_for_response("trai");
			if(which_talk_entry < 0) which_talk_entry = scan_for_response("ench");
			if(which_talk_entry == -1) goto SPECIAL_DUNNO;
			break;
		case TALK_SELL:
		SPECIAL_SELL:
			which_talk_entry = scan_for_response("sell");
			if(which_talk_entry == -1) goto SPECIAL_DUNNO;
			break;
		case TALK_RECORD:
			if(univ.party.save_talk(univ.town.cur_talk().people[store_personality % univ.town.cur_talk().stride()].title, univ.town->name, save_talk_str1, save_talk_str2)) {
				give_help(57,0);
				play_sound(0);
				ASB("Added to conversation notes.");
			} else ASB("This is already saved.");
			print_buf();
			return;
		case TALK_DONE:
		SPECIAL_DONE:
			end_talk_mode();
			return;
		case TALK_BACK:
			// In legacy behavior, this should only happen if there's nothing to go back to. In that case, do nothing.
			if(has_feature_flag("talk-go-back", "StackV1")){
				if(!dialog_history.empty()){
					dialog_history_t last_state;
					do{
						last_state = dialog_history.back();
						dialog_history.pop_back();
						if(last_state.special_node){
							handle_talk_node(last_state.node, true);
							return;
						}
					// If they ended up in the same node, don't treat it as a step back until we get to different text.
					}while(!dialog_history.empty() && save_talk_str1 == last_state.text.first && save_talk_str2 == last_state.text.second);
					can_save_talk = last_state.can_record;
					save_talk_str1 = last_state.text.first;
					save_talk_str2 = last_state.text.second;
					goto FINISH_TALK_NODE;
				}
			}
			return;
		case TALK_ASK: // ask about
			save_talk_str1 = get_text_response("Ask about what?", 8);
			strncpy(asked, save_talk_str1.c_str(), 4);
			if(strnicmp(asked, "name", 4) == 0) goto SPECIAL_NAME;
			if(strnicmp(asked, "look", 4) == 0) goto SPECIAL_LOOK;
			if(strnicmp(asked, "job", 3) == 0)  goto SPECIAL_JOB;
			if(strnicmp(asked, "work", 4) == 0) goto SPECIAL_JOB;
			if(strnicmp(asked, "bye", 3) == 0)  goto SPECIAL_DONE;
			if(strnicmp(asked, "buy", 3) == 0)  goto SPECIAL_BUY;
			if(strnicmp(asked, "sell", 4) == 0) goto SPECIAL_SELL;
			which_talk_entry = scan_for_response(asked);
			if(which_talk_entry == -1) goto SPECIAL_DUNNO;
			break;
	}
	
	ttype = univ.town.cur_talk().talk_nodes[which_talk_entry].type;
	a = univ.town.cur_talk().talk_nodes[which_talk_entry].extras[0];
	b = univ.town.cur_talk().talk_nodes[which_talk_entry].extras[1];
	c = univ.town.cur_talk().talk_nodes[which_talk_entry].extras[2];
	d = univ.town.cur_talk().talk_nodes[which_talk_entry].extras[3];
	
	save_talk_str1 = univ.town.cur_talk().talk_nodes[which_talk_entry].str1;
	save_talk_str2 = univ.town.cur_talk().talk_nodes[which_talk_entry].str2;
	
	can_save_talk = true;
	
	switch(ttype) {
		case eTalkNode::REGULAR:
			break;
		case eTalkNode::DEP_ON_SDF:
			if(PSD[a][b] > c) {
				save_talk_str1 = save_talk_str2;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::SET_SDF:
			PSD[a][b] = c;
			break;
		case eTalkNode::INN:
			if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
			}
			else {
				talk_end_forced = true;
				univ.party.gold -= a;
				put_pc_screen();
				do_rest(700, 30 * b, 25 * b);
				univ.party.town_loc.x = c;
				univ.party.town_loc.y = d;
				center = univ.party.town_loc;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::DEP_ON_TIME:
			if(day_reached((unsigned char) a,0)) {
				save_talk_str1 = save_talk_str2;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::DEP_ON_TIME_AND_EVENT:
			if(day_reached((unsigned char) a,(unsigned char) b)) {
				save_talk_str1 = save_talk_str2;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::DEP_ON_TOWN:
			if(univ.party.town_num != a) {
				save_talk_str1 = save_talk_str2;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::TRAINING:
			save_talk_str1 = "You conclude your training.";
			save_talk_str2 = "";
			can_save_talk = false;
			if((get_pc = select_pc(eSelectPC::ONLY_CAN_TRAIN,"Train who?")) < univ.no_active_pc()) {
				spend_xp(get_pc,1, nullptr);
			}
			goto RECORD_WHICH_NODE;
		case eTalkNode::SHOP:
			if(!start_shop_mode(b,a,save_talk_str1,true)){
				if(!start_shop_mode_other_pc()){
					univ.cur_pc = store_cur_pc;

					// Second string of shop talk node: Custom message for when shop is empty
					if(!save_talk_str2.empty()){
						save_talk_str1 = save_talk_str2;
						save_talk_str2 = "";
					}else{
						save_talk_str1 = "There is nothing available to buy.";
					}
				}
			}else{
				can_save_talk = false;
			}
			goto RECORD_WHICH_NODE;
		case eTalkNode::JOB_BANK:
			if(a < univ.party.job_banks.size() && univ.party.job_banks[a].anger >= 50) {
				save_talk_str1 = save_talk_str2;
				save_talk_str2 = "";
				break;
			} else {
				show_job_bank(a, save_talk_str1.c_str());
				goto RECORD_WHICH_NODE;
			}
		case eTalkNode::SELL_WEAPONS:
			run_modern_sell(MODE_SELL_WEAP);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::SELL_ARMOR:
			run_modern_sell(MODE_SELL_ARMOR);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::SELL_ITEMS:
			run_modern_sell(MODE_SELL_ANY);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::IDENTIFY:
			shop_identify_cost = a;
			shop_recharge_limit = b;
			shop_recharge_amount = c;
			run_modern_item_service(MODE_IDENTIFY);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::ENCHANT:
			shop_identify_cost = a;
			shop_recharge_limit = b;
			shop_recharge_amount = c;
			run_modern_item_service(MODE_ENCHANT);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::RECHARGE:
			shop_identify_cost = a;
			shop_recharge_limit = b;
			shop_recharge_amount = c;
			run_modern_item_service(MODE_RECHARGE);
			can_save_talk = false;
			save_talk_str1 = "You conclude your business.";
			save_talk_str2 = "";
			goto FINISH_TALK_NODE;
		case eTalkNode::BUY_INFO:
			if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
			}
			else {
				univ.party.gold -= a;
				put_pc_screen();
				
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::BUY_SDF:
			if((univ.party.sd_legit(b,c)) && (PSD[b][c] == d)) {
				save_talk_str1 = "You've already learned that.";
				can_save_talk = false;
			}
			else if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
			}
			else {
				univ.party.gold -= a;
				put_pc_screen();
				if(univ.party.sd_legit(b,c))
					PSD[b][c] = d;
				else showError("Invalid Stuff Done flag called in conversation.");
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::BUY_SHIP:
			if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
				save_talk_str2 = "";
				break;
			} else {
				using namespace std::placeholders;
				auto& boats = univ.party.boats;
				b = minmax(0, boats.size() - 1, b);
				c = minmax(0, boats.size() - b, c);
				auto iter = std::find_if(boats.begin() + b, boats.begin() + b + c, std::bind(&cVehicle::property, _1));
				if(iter != boats.end()) {
					univ.party.gold -= a;
					put_pc_screen();
					iter->property = false;
					save_talk_str2 = "";
				} else {
					save_talk_str1 = "There are no boats left.";
					save_talk_str2 = "";
					can_save_talk = false;
				}
			}
			break;
		case eTalkNode::BUY_HORSE:
			if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
				save_talk_str2 = "";
				break;
			} else {
				using namespace std::placeholders;
				auto& horses = univ.party.horses;
				b = minmax(0, horses.size() - 1, b);
				c = minmax(0, horses.size() - b, c);
				auto iter = std::find_if(horses.begin() + b, horses.begin() + b + c, std::bind(&cVehicle::property, _1));
				if(iter != horses.end()) {
					univ.party.gold -= a;
					put_pc_screen();
					iter->property = false;
				} else {
					save_talk_str1 = "There are no horses left.";
					can_save_talk = false;
				}
				save_talk_str2 = "";
			}
			break;
		case eTalkNode::BUY_SPEC_ITEM:
			if(univ.party.spec_items.count(a)) {
				save_talk_str1 = "You already have it.";
				can_save_talk = false;
			}
			else if(univ.party.gold < b) {
				save_talk_str1 = save_talk_str2;
			}
			else {
				univ.party.gold -= b;
				put_pc_screen();
				univ.party.spec_items.insert(a);
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::RECEIVE_QUEST:
			if(a < 0 || a >= univ.scenario.quests.size()) {
				showError("Tried to give a nonexistent quest!");
				return;
			}
			switch(univ.party.active_quests[a].status) {
				case eQuestStatus::AVAILABLE:
					univ.party.active_quests[a] = cJob(univ.party.calc_day());
					break;
				case eQuestStatus::STARTED:
					break;
				case eQuestStatus::COMPLETED:
					save_talk_str1 = save_talk_str2;
					break;
				case eQuestStatus::FAILED:
					// TODO: How to handle this?
					return;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::BUY_TOWN_LOC:
			if(univ.scenario.towns[b]->can_find) {
				save_talk_str1 = "You've already learned that.";
			}
			else if(univ.party.gold < a) {
				save_talk_str1 = save_talk_str2;
			}
			else {
				univ.party.gold -= a;
				put_pc_screen();
				univ.scenario.towns[b]->can_find = true;
			}
			save_talk_str2 = "";
			break;
		case eTalkNode::END_FORCE:
			talk_end_forced = true;
			break;
		case eTalkNode::END_FIGHT:
			if(store_m_num >= 0 && store_m_num < univ.town.monst.size()) {
				univ.town.monst[store_m_num].attitude = eAttitude::HOSTILE_A;
				univ.town.monst[store_m_num].mobility = 1;
			}
			talk_end_forced = true;
			break;
		case eTalkNode::END_ALARM:
			make_town_hostile();
			talk_end_forced = true;
			break;
		case eTalkNode::END_DIE:
			if(store_m_num >= 0 && store_m_num < univ.town.monst.size()) {
				// TODO: Any reason not to call something like kill_monst?
				univ.town.monst[store_m_num].active = eCreatureStatus::DEAD;
				// Special killing effects
				if(univ.party.sd_legit(univ.town.monst[store_m_num].spec1,univ.town.monst[store_m_num].spec2))
					PSD[univ.town.monst[store_m_num].spec1][univ.town.monst[store_m_num].spec2] = 1;
			}
			talk_end_forced = true;
			break;
			// TODO: Strings resulting from this don't seem to be recordable; whyever not!?
		case eTalkNode::CALL_TOWN_SPEC:
			run_special(eSpecCtx::TALK, eSpecCtxType::TOWN, a, univ.party.town_loc, &s1, &s2);
			// check s1 & s2 to see if we got diff str, and, if so, munch old strs
			if((s1 >= 0) || (s2 >= 0)) {
				save_talk_str1 = s1 >= 0 ? univ.town->spec_strs[s1] : "";
				save_talk_str2 = s2 >= 0 ? univ.town->spec_strs[s2] : "";
			}
			univ.get_strs(save_talk_str1, save_talk_str2, eSpecCtxType::TOWN, s1, s2);
			put_pc_screen();
			put_item_screen(stat_window);
			break;
		case eTalkNode::CALL_SCEN_SPEC:
			run_special(eSpecCtx::TALK, eSpecCtxType::SCEN, a, univ.party.town_loc, &s1, &s2);
			// check s1 & s2 to see if we got diff str, and, if so, munch old strs
			if((s1 >= 0) || (s2 >= 0)) {
				save_talk_str1 = s1 >= 0 ? univ.scenario.spec_strs[s1] : "";
				save_talk_str2 = s2 >= 0 ? univ.scenario.spec_strs[s2] : "";
			}
			univ.get_strs(save_talk_str1, save_talk_str2, eSpecCtxType::SCEN, s1, s2);
			put_pc_screen();
			put_item_screen(stat_window);
			break;
	}

	if(false){
	RECORD_WHICH_NODE:
		if(!is_redo) dialog_history.push_back({false, true, which_talk_entry, {"", ""}});
		return;
	}

FINISH_TALK_NODE:
	dialog_history.push_back({can_save_talk, false, -1, {save_talk_str1, save_talk_str2}});
	return;
}

void do_sign(short town_num, short which_sign, short sign_type) {
	std::string sign_text;
	
	set_cursor(sword_curs);
	
	cChoiceDlog sign("view-sign");
	cPict& pict = dynamic_cast<cPict&>(sign->getControl("ter"));
	
	store_sign_mode = sign_type;
	pict.setPict(univ.scenario.ter_types[sign_type].picture);
	
	// TODO: Why is town_num unused?
	// Seems like it could cause the wrong sign to show sometimes,
	// like when you're in one outdoor section viewing a sign in
	// an adjacent section
	if(town_num >= 200) {
		town_num -= 200;
		sign_text = univ.out->sign_locs[which_sign].text;
	}
	else {
		sign_text = univ.town->sign_locs[which_sign].text;
	}
	(void) town_num;
	sign->getControl("sign").setText(sign_text);
	
	sign.show();
}

void save_prefs(){
	bool success = sync_prefs();
	if(!success){
		showWarning("There was a problem writing to the preferences file. When the game is next run the preferences will revert to their previously set values.","Should you manage to resolve the problem without closing the program, simply open the preferences screen and click \"OK\" to try again.");
	}
}

void autosave_preferences(cDialog* parent);

static bool prefs_autosave_event_filter(cDialog& me, std::string id, eKeyMod mod) {
	if(id == "autosave-toggle"){
		dynamic_cast<cLed&>(me["autosave-toggle"]).defaultClickHandler(me, id, mod);
		if(dynamic_cast<cLed&>(me["autosave-toggle"]).getState() != led_off){
			me["autosave-details"].show();
		}
		else{
			me["autosave-details"].hide();
		}
	}else if(id == "autosave-details"){
		autosave_preferences(&me);
	}
	// Messy: Using the same handler for the autosave buttons in the main preferences,
	// and the buttons in the autosave details window.
	else{
		bool did_cancel = false;
		bool save_ok = false;

		if(id == "okay") {
			save_ok = me.toast(true);
		} else if(id == "cancel") {
			me.toast(false);
			did_cancel = true;
		}

		if(!did_cancel && save_ok) {
			try {
				const std::string max_files = dynamic_cast<cTextField&>(me["max-files"]).getText();
				set_pref("Autosave_Max", std::stoi(max_files));
			} catch(...) {
				set_pref("Autosave_Max", MAX_AUTOSAVE_DEFAULT);
			}
			for(cDialogIterator iter = me.begin(); iter != me.end(); ++iter){
				std::string id = iter->first;
				cControl* ctrl = iter->second;
				cLed* led = dynamic_cast<cLed*>(ctrl);
				if(led != nullptr){
					set_pref("Autosave_" + id, led->getState() != led_off);
				}
			}
			save_prefs();
		}
	}
	return true;
}

void autosave_preferences(cDialog* parent) {
	if(composited_dialogs()) {
		moddlg::cSpec spec;
		spec.id = "pref-autosave";
		spec.title = "Autosave Preferences";
		spec.pic = {16, static_cast<short>(PIC_DLOG), true};
		spec.inputs.push_back({"max-files", "Max autosave files:",
			std::to_string(get_int_pref("Autosave_Max", MAX_AUTOSAVE_DEFAULT)), true, 4, false});
		for(const char* trigger : {"RestComplete", "TownWaitComplete", "Eat", "EnterTown", "ExitTown", "EndOutdoorCombat"}) {
			moddlg::cToggle toggle;
			toggle.id = trigger;
			toggle.label = trigger;
			toggle.value = check_autosave_trigger(trigger);
			spec.toggles.push_back(std::move(toggle));
		}
		spec.buttons = {mk_cancel("cancel", "Cancel"), mk_ok("okay", "OK")};
		spec.default_btn = "okay";
		spec.escape_btn = "cancel";
		spec.on_button = [&spec](moddlg::cSpec& sp, const std::string& id, long) {
			if(id != "okay") return false;
			try {
				set_pref("Autosave_Max", std::stoi(sp.inputs.empty() ? "0" : sp.inputs.front().value));
			} catch(...) {
				set_pref("Autosave_Max", MAX_AUTOSAVE_DEFAULT);
			}
			for(const auto& toggle : sp.toggles)
				set_pref("Autosave_" + toggle.id, toggle.value);
			save_prefs();
			return false;
		};
		moddlg::show(spec);
		return;
	}
	cDialog prefsDlog(*ResMgr::dialogs.get("pref-autosave"), parent);

	int max_autosaves = get_int_pref("Autosave_Max", MAX_AUTOSAVE_DEFAULT);
	cTextField& max_files = dynamic_cast<cTextField&>(prefsDlog["max-files"]);
	max_files.setText(std::to_string(max_autosaves));

	for(cDialogIterator iter = prefsDlog.begin(); iter != prefsDlog.end(); ++iter){
		std::string id = iter->first;
		cControl* ctrl = iter->second;
		cLed* led = dynamic_cast<cLed*>(ctrl);
		if(led != nullptr){
			led->setState(check_autosave_trigger(id) ? led_red : led_off);
		}
	}
	prefsDlog.attachClickHandlers(&prefs_autosave_event_filter, {"okay", "cancel"});
	prefsDlog.run();
}


static bool prefs_event_filter (cDialog& me, std::string id, eKeyMod) {
	bool did_cancel = false;
	
	if(id == "okay") {
		me.toast(true);
	} else if(id == "cancel") {
		me.toast(false);
		did_cancel = true;
	}
	
	if(!did_cancel) {
		std::string cur_display_mode = dynamic_cast<cLedGroup&>(me["display"]).getSelected();
		// TODO: Make an enum for the display mode
		if(cur_display_mode == "mid") set_pref("DisplayMode", 0);
		else if(cur_display_mode == "tl") set_pref("DisplayMode", 1);
		else if(cur_display_mode == "tr") set_pref("DisplayMode", 2);
		else if(cur_display_mode == "bl") set_pref("DisplayMode", 3);
		else if(cur_display_mode == "br") set_pref("DisplayMode", 4);
		else if(cur_display_mode == "win") set_pref("DisplayMode", 5);
		set_pref("PlaySounds", dynamic_cast<cLed&>(me["nosound"]).getState() == led_off);

		set_pref("DirectionalKeyScrolling", dynamic_cast<cLed&>(me["screen-shift"]).getState() != led_off);
		set_pref("FancyFilePicker", dynamic_cast<cLed&>(me["fancypicker"]).getState() != led_off);
		set_pref("Autosave", dynamic_cast<cLed&>(me["autosave-toggle"]).getState() != led_off);
		set_pref("ShowInstantHelp", dynamic_cast<cLed&>(me["nohelp"]).getState() == led_off);
		
		if(overall_mode == MODE_STARTUP && !party_in_memory) {
			set_pref("EasyMode", dynamic_cast<cLed&>(me["easier"]).getState() != led_off);
			set_pref("LessWanderingMonsters", dynamic_cast<cLed&>(me["lesswm"]).getState() != led_off);
		} else {
			univ.party.easy_mode = dynamic_cast<cLed&>(me["easier"]).getState() != led_off;
			univ.party.less_wm = dynamic_cast<cLed&>(me["lesswm"]).getState() != led_off;
		}
		set_pref("ShowStartupSplash", dynamic_cast<cLed&>(me["skipsplash"]).getState() == led_off);
		set_pref("TargetLock", dynamic_cast<cLed&>(me["target-lock"]).getState() != led_off);

		std::string speed = dynamic_cast<cLedGroup&>(me["speed"]).getSelected();
		/* TODO: Should I add these additional preferences from Windows?
		party.stuff_done[SDF_NO_TARGET_LINE] = cd_get_led(1099,50);
		party.stuff_done[SDF_LESS_SOUND] = cd_get_led(1099,52);
		party.stuff_done[SDF_FASTER_BOOM_SPACES] = cd_get_led(1099,56);
		party.stuff_done[SDF_ASK_ABOUT_TEXT_BOX] = cd_get_led(1099,60);
		*/
		if(speed == "fast")
			set_pref("GameSpeed", 0);
		else if(speed == "med")
			set_pref("GameSpeed", 1);
		else if(speed == "slow")
			set_pref("GameSpeed", 2);
		else if(speed == "snail")
			set_pref("GameSpeed", 3);
		std::string winsize = dynamic_cast<cLedGroup&>(me["winsize"]).getSelected();
		if(winsize == "720") {
			set_pref("MainWindowW", 1280);
			set_pref("MainWindowH", 720);
		} else if(winsize == "900") {
			set_pref("MainWindowW", 1600);
			set_pref("MainWindowH", 900);
		} else if(winsize == "1080") {
			set_pref("MainWindowW", 1920);
			set_pref("MainWindowH", 1080);
		}
		std::string scale = dynamic_cast<cLedGroup&>(me["scaleui"]).getSelected();
		if(scale == "1")
			set_pref("UIScale", 1.0);
		else if(scale == "1_5")
			set_pref("UIScale", 1.5);
		else if(scale == "2")
			set_pref("UIScale", 2.0);
		else if(scale == "3")
			set_pref("UIScale", 3.0);
		else if(scale == "4")
			set_pref("UIScale", 4.0);
		std::string scale_map = dynamic_cast<cLedGroup&>(me["scalemap"]).getSelected();
		if(scale_map == "1")
			set_pref("UIScaleMap", 1.0);
		else if(scale_map == "1_5")
			set_pref("UIScaleMap", 1.5);
		else if(scale_map == "2")
			set_pref("UIScaleMap", 2.0);
		else if(scale_map == "3")
			set_pref("UIScaleMap", 3.0);
		else if(scale_map == "4")
			set_pref("UIScaleMap", 4.0);
	}
	save_prefs();
	return true;
}

static bool reset_help(cDialog& me, std::string, eKeyMod) {
	if(cChoiceDlog("confirm-reset-help", {"yes", "no"}, &me).show() == "yes")
		clear_pref("ReceivedHelp");
	return true;
}

static void show_preferences_modern() {
	struct prefs_state {
		std::string display = "win";
		std::string winsize = "720";
		std::string speed = "med";
		std::string keyshift = "target-adjacent";
		std::string ui_scale = "1";
		std::string map_scale = "1";
		bool nosound = false;
		bool fancypicker = true;
		bool autosave = true;
		bool easier = false;
		bool lesswm = false;
		bool skipsplash = false;
		bool nohelp = false;
		bool target_lock = true;
	} st;

	switch(get_int_pref("DisplayMode", 5)) {
		case 0: st.display = "mid"; break;
		case 1: st.display = "tl"; break;
		case 2: st.display = "tr"; break;
		case 3: st.display = "bl"; break;
		case 4: st.display = "br"; break;
		default: st.display = "win"; break;
	}
	{
		int w = get_int_pref("MainWindowW", 1280), h = get_int_pref("MainWindowH", 720);
		if(w == 1600 && h == 900) st.winsize = "900";
		else if(w == 1920 && h == 1080) st.winsize = "1080";
		else st.winsize = "720";
	}
	switch(get_int_pref("GameSpeed")) {
		case 0: st.speed = "fast"; break;
		case 2: st.speed = "slow"; break;
		case 3: st.speed = "snail"; break;
		default: st.speed = "med"; break;
	}
	st.keyshift = get_bool_pref("DirectionalKeyScrolling", false) ? "screen" : "target-adjacent";
	double ui_scale = get_float_pref("UIScale", fallback_scale());
	if(ui_scale > 0.95 && ui_scale < 1.05) st.ui_scale = "1";
	else if(ui_scale > 1.45 && ui_scale < 1.55) st.ui_scale = "1_5";
	else if(ui_scale > 1.95 && ui_scale < 2.05) st.ui_scale = "2";
	else if(ui_scale > 2.95 && ui_scale < 3.05) st.ui_scale = "3";
	else if(ui_scale > 3.95 && ui_scale < 4.05) st.ui_scale = "4";
	else st.ui_scale = "other";
	double ui_map_scale = get_ui_scale_map();
	if(ui_map_scale > 0.95 && ui_map_scale < 1.05) st.map_scale = "1";
	else if(ui_map_scale > 1.45 && ui_map_scale < 1.55) st.map_scale = "1_5";
	else if(ui_map_scale > 1.95 && ui_map_scale < 2.05) st.map_scale = "2";
	else if(ui_map_scale > 2.95 && ui_map_scale < 3.05) st.map_scale = "3";
	else if(ui_map_scale > 3.95 && ui_map_scale < 4.05) st.map_scale = "4";
	else st.map_scale = "other";
	st.nosound = !get_bool_pref("PlaySounds", true);
	st.fancypicker = get_bool_pref("FancyFilePicker", true);
	st.autosave = get_bool_pref("Autosave", true);
	if(overall_mode == MODE_STARTUP && !party_in_memory) {
		st.easier = get_bool_pref("EasyMode");
		st.lesswm = get_bool_pref("LessWanderingMonsters");
	} else {
		st.easier = univ.party.easy_mode;
		st.lesswm = univ.party.less_wm;
	}
	st.skipsplash = !get_bool_pref("ShowStartupSplash", true);
	st.nohelp = !get_bool_pref("ShowInstantHelp", true);
	st.target_lock = get_bool_pref("TargetLock", true);

	int store_display_mode = get_int_pref("DisplayMode", 5);
	double store_ui_scale = get_float_pref("UIScale", fallback_scale());
	double store_map_scale = get_ui_scale_map();
	int store_w = get_int_pref("MainWindowW", 1280);
	int store_h = get_int_pref("MainWindowH", 720);

	moddlg::cSpec spec;
	spec.id = "preferences";
	spec.title = "Blades of Exile Preferences";
	spec.pic = {16, static_cast<short>(PIC_DLOG), true};
	spec.fullscreen = true;

	auto add_chip_row = [&spec](const std::string& label,
		const std::vector<std::pair<std::string, std::string>>& opts, const std::string& active) {
		moddlg::cChipRow row;
		row.label = label;
		for(const auto& opt : opts) {
			moddlg::cChip chip;
			chip.id = opt.first;
			chip.label = opt.second;
			chip.active = opt.first == active;
			row.chips.push_back(std::move(chip));
		}
		spec.chip_rows.push_back(std::move(row));
	};

	auto refresh = [&spec, &st, &add_chip_row]() {
		spec.chip_rows.clear();
		spec.toggles.clear();
		spec.paragraphs.clear();
		spec.paragraphs.push_back("Changes take effect when you press OK.");

		add_chip_row("Display:", {{"disp-mid", "Center"}, {"disp-tl", "Top Left"},
			{"disp-tr", "Top Right"}, {"disp-bl", "Bottom Left"},
			{"disp-br", "Bottom Right"}, {"disp-win", "Window"}},
			"disp-" + st.display);
		add_chip_row("Window size:", {{"size-720", "720p"}, {"size-900", "900p"}, {"size-1080", "1080p"}},
			"size-" + st.winsize);
		add_chip_row("Game speed:", {{"speed-fast", "Fast"}, {"speed-med", "Medium"},
			{"speed-slow", "Slow"}, {"speed-snail", "Quite Slow"}}, "speed-" + st.speed);
		add_chip_row("Directional keys:", {{"keys-target", "Select adjacent tiles"},
			{"keys-screen", "Move the screen"}}, "keys-" + st.keyshift);

		std::vector<std::pair<std::string, std::string>> ui_opts;
		auto add_scale = [&](const std::string& id, const std::string& label, double scale) {
			if(scale <= fallback_scale() + 0.01) ui_opts.push_back({id, label});
		};
		add_scale("ui-1", "1", 1.0);
		add_scale("ui-1_5", "1.5", 1.5);
		add_scale("ui-2", "2", 2.0);
		add_scale("ui-3", "3", 3.0);
		add_scale("ui-4", "4", 4.0);
		std::string ui_active = "ui-" + st.ui_scale;
		if(st.ui_scale == "other") {
			ui_opts.push_back({"ui-other", "Custom"});
			ui_active = "ui-other";
		}
		add_chip_row("UI scale:", ui_opts, ui_active);
		add_chip_row("Minimap scale:", {{"map-1", "1"}, {"map-1_5", "1.5"}, {"map-2", "2"},
			{"map-3", "3"}, {"map-4", "4"}}, "map-" + st.map_scale);

		auto add_toggle = [&spec](const std::string& id, const std::string& label, bool value) {
			moddlg::cToggle toggle;
			toggle.id = id;
			toggle.label = label;
			toggle.value = value;
			spec.toggles.push_back(std::move(toggle));
		};
		add_toggle("nosound", "No sounds", st.nosound);
		add_toggle("fancypicker", "Use in-game save file browser", st.fancypicker);
		add_toggle("autosave-toggle", "Autosave", st.autosave);
		add_toggle("easier", "Make game easier (monsters much weaker)", st.easier);
		add_toggle("lesswm", "Fewer wandering monsters", st.lesswm);
		add_toggle("skipsplash", "Skip splash screen on startup", st.skipsplash);
		add_toggle("nohelp", "Never show instant help", st.nohelp);
		add_toggle("target-lock", "Shift screen to show more enemies in range", st.target_lock);
	};
	refresh();

	spec.buttons = {mk_cancel("cancel", "Cancel"), mk_neutral("resethelp", "Reset Help"),
		mk_neutral("autosave-details", "Autosave Details"), mk_ok("okay", "OK")};
	spec.default_btn = "okay";
	spec.escape_btn = "cancel";
	spec.on_chip = [&spec, &st, &refresh](moddlg::cSpec&, const std::string& id) {
		auto prefix = [&id](const char* pre) { return id.rfind(pre, 0) == 0; };
		if(prefix("disp-")) st.display = id.substr(5);
		else if(prefix("size-")) st.winsize = id.substr(5);
		else if(prefix("speed-")) st.speed = id.substr(6);
		else if(prefix("keys-")) st.keyshift = id == "keys-screen" ? "screen" : "target-adjacent";
		else if(prefix("ui-1")) st.ui_scale = id.substr(3);
		else if(prefix("ui-other")) return;
		else if(prefix("map-")) st.map_scale = id.substr(4);
		else return;
		refresh();
	};
	spec.on_toggle = [&st](moddlg::cSpec&, const std::string& id, bool value) {
		if(id == "nosound") st.nosound = value;
		else if(id == "fancypicker") st.fancypicker = value;
		else if(id == "autosave-toggle") st.autosave = value;
		else if(id == "easier") st.easier = value;
		else if(id == "lesswm") st.lesswm = value;
		else if(id == "skipsplash") st.skipsplash = value;
		else if(id == "nohelp") st.nohelp = value;
		else if(id == "target-lock") st.target_lock = value;
	};
	spec.on_button = [&st, store_display_mode, store_ui_scale, store_map_scale, store_w, store_h](moddlg::cSpec&, const std::string& id, long) {
		if(id == "autosave-details") {
			autosave_preferences(nullptr);
			return true;
		}
		if(id == "resethelp") {
			if(cChoiceDlog("confirm-reset-help", {"yes", "no"}).show() == "yes")
				clear_pref("ReceivedHelp");
			return true;
		}
		if(id != "okay") return false;

		if(st.display == "mid") set_pref("DisplayMode", 0);
		else if(st.display == "tl") set_pref("DisplayMode", 1);
		else if(st.display == "tr") set_pref("DisplayMode", 2);
		else if(st.display == "bl") set_pref("DisplayMode", 3);
		else if(st.display == "br") set_pref("DisplayMode", 4);
		else set_pref("DisplayMode", 5);
		set_pref("PlaySounds", !st.nosound);
		set_pref("DirectionalKeyScrolling", st.keyshift == "screen");
		set_pref("FancyFilePicker", st.fancypicker);
		set_pref("Autosave", st.autosave);
		set_pref("ShowInstantHelp", !st.nohelp);
		if(overall_mode == MODE_STARTUP && !party_in_memory) {
			set_pref("EasyMode", st.easier);
			set_pref("LessWanderingMonsters", st.lesswm);
		} else {
			univ.party.easy_mode = st.easier;
			univ.party.less_wm = st.lesswm;
		}
		set_pref("ShowStartupSplash", !st.skipsplash);
		set_pref("TargetLock", st.target_lock);
		if(st.speed == "fast") set_pref("GameSpeed", 0);
		else if(st.speed == "slow") set_pref("GameSpeed", 2);
		else if(st.speed == "snail") set_pref("GameSpeed", 3);
		else set_pref("GameSpeed", 1);
		if(st.winsize == "900") {
			set_pref("MainWindowW", 1600);
			set_pref("MainWindowH", 900);
		} else if(st.winsize == "1080") {
			set_pref("MainWindowW", 1920);
			set_pref("MainWindowH", 1080);
		} else {
			set_pref("MainWindowW", 1280);
			set_pref("MainWindowH", 720);
		}
		auto scale_value = [](const std::string& which) -> double {
			if(which == "1") return 1.0;
			if(which == "1_5") return 1.5;
			if(which == "2") return 2.0;
			if(which == "3") return 3.0;
			if(which == "4") return 4.0;
			return -1.0;
		};
		double new_ui = scale_value(st.ui_scale);
		if(new_ui > 0) set_pref("UIScale", new_ui);
		double new_map = scale_value(st.map_scale);
		if(new_map > 0) set_pref("UIScaleMap", new_map);
		save_prefs();

		if(get_int_pref("DisplayMode", 5) != store_display_mode
			|| get_float_pref("UIScale", fallback_scale()) != store_ui_scale
			|| get_ui_scale_map() != store_map_scale
			|| get_int_pref("MainWindowW", 1280) != store_w
			|| get_int_pref("MainWindowH", 720) != store_h)
			changed_display_mode = true;
		return false;
	};
	moddlg::show(spec);
}

void pick_preferences(bool record) {
	if(record && recording){
		record_action("pick_preferences", "");
	}

	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		show_preferences_modern();
		return;
	}
	
	cDialog prefsDlog(*ResMgr::dialogs.get("preferences"));
	prefsDlog.attachClickHandlers(&prefs_autosave_event_filter, {"autosave-toggle", "autosave-details"});
	prefsDlog.attachClickHandlers(&prefs_event_filter, {"okay", "cancel"});
	prefsDlog.attachClickHandlers(&reset_help, {"resethelp"});

	cLedGroup& displayMode = dynamic_cast<cLedGroup&>(prefsDlog["display"]);
	switch(get_int_pref("DisplayMode", 5)) {
		case 0:
			displayMode.setSelected("mid");
			break;
		case 1:
			displayMode.setSelected("tl");
			break;
		case 2:
			displayMode.setSelected("tr");
			break;
		case 3:
			displayMode.setSelected("bl");
			break;
		case 4:
			displayMode.setSelected("br");
			break;
		case 5:
			displayMode.setSelected("win");
			break;
	}
	
	// Window size presets (the HUD remake window does not resize).
	cLedGroup& winSize = dynamic_cast<cLedGroup&>(prefsDlog["winsize"]);
	{
		int w = get_int_pref("MainWindowW", 1280), h = get_int_pref("MainWindowH", 720);
		if(w == 1600 && h == 900)
			winSize.setSelected("900");
		else if(w == 1920 && h == 1080)
			winSize.setSelected("1080");
		else
			winSize.setSelected("720");
	}
	
	dynamic_cast<cLed&>(prefsDlog["nosound"]).setState(get_bool_pref("PlaySounds", true) ? led_off : led_red);
	dynamic_cast<cLed&>(prefsDlog["fancypicker"]).setState(get_bool_pref("FancyFilePicker", true) ? led_red : led_off);
	bool autosave_on = get_bool_pref("Autosave", true);
	dynamic_cast<cLed&>(prefsDlog["autosave-toggle"]).setState(autosave_on ? led_red : led_off);
	if(!autosave_on)
		prefsDlog["autosave-details"].hide();
	dynamic_cast<cLed&>(prefsDlog["nohelp"]).setState(get_bool_pref("ShowInstantHelp", true) ? led_off : led_red);
	if(overall_mode == MODE_STARTUP && !party_in_memory) {
		dynamic_cast<cLed&>(prefsDlog["easier"]).setState(get_bool_pref("EasyMode") ? led_red : led_off);
		dynamic_cast<cLed&>(prefsDlog["lesswm"]).setState(get_bool_pref("LessWanderingMonsters") ? led_red : led_off);
	} else {
		dynamic_cast<cLed&>(prefsDlog["easier"]).setState(univ.party.easy_mode ? led_red : led_off);
		dynamic_cast<cLed&>(prefsDlog["lesswm"]).setState(univ.party.less_wm ? led_red : led_off);
	}
	dynamic_cast<cLed&>(prefsDlog["skipsplash"]).setState(get_bool_pref("ShowStartupSplash", true) ? led_off : led_red);
	cLedGroup& gameSpeed = dynamic_cast<cLedGroup&>(prefsDlog["speed"]);
	switch(get_int_pref("GameSpeed")) {
		case 0:
			gameSpeed.setSelected("fast");
			break;
		case 1:
			gameSpeed.setSelected("med");
			break;
		case 2:
			gameSpeed.setSelected("slow");
			break;
		case 3:
			gameSpeed.setSelected("snail");
			break;
	}

	dynamic_cast<cLed&>(prefsDlog["target-lock"]).setState(get_bool_pref("TargetLock", true) ? led_red : led_off);	

	cLedGroup& keyshiftOptions = dynamic_cast<cLedGroup&>(prefsDlog["keyshift-options"]);
	if(get_bool_pref("DirectionalKeyScrolling", false)){
		keyshiftOptions.setSelected("screen-shift");
	}else{
		keyshiftOptions.setSelected("target-adjacent");
	}

	cLedGroup& uiScale = dynamic_cast<cLedGroup&>(prefsDlog["scaleui"]);
	// Show the stored preference, not the effective scale: the game may be
	// running at a larger scale than the player asked for because the window has
	// a 1280x720 minimum (see effective_ui_scale() in boe.graphics.cpp).
	double ui_scale = get_float_pref("UIScale", fallback_scale());
	if (ui_scale>0.95 && ui_scale<1.05) uiScale.setSelected("1");
	else if (ui_scale>1.45 && ui_scale<1.55) uiScale.setSelected("1_5");
	else if (ui_scale>1.95 && ui_scale<2.05) uiScale.setSelected("2");
	else if (ui_scale>2.95 && ui_scale<3.05) uiScale.setSelected("3");
	else if (ui_scale>3.95 && ui_scale<4.05) uiScale.setSelected("4");
	else uiScale.setSelected("other");

	// Disable buttons for scales that won't fit on player's screen:
	double max_main_window_scale = fallback_scale();
	if(max_main_window_scale < 4.0){
		uiScale["4"].hide();
	}
	if(max_main_window_scale < 3.0){
		uiScale["3"].hide();
	}
	if(max_main_window_scale < 2.0){
		uiScale["2"].hide();
	}
	if(max_main_window_scale < 1.5){
		uiScale["1_5"].hide();
	}

	cLedGroup& uiMapScale = dynamic_cast<cLedGroup&>(prefsDlog["scalemap"]);
	double ui_map_scale = get_ui_scale_map();
	if (ui_map_scale>0.95 && ui_map_scale<1.05) uiMapScale.setSelected("1");
	else if (ui_map_scale>1.45 && ui_map_scale<1.55) uiMapScale.setSelected("1_5");
	else if (ui_map_scale>1.95 && ui_map_scale<2.05) uiMapScale.setSelected("2");
	else if (ui_map_scale>2.95 && ui_map_scale<3.05) uiMapScale.setSelected("3");
	else if (ui_map_scale>3.95 && ui_map_scale<4.05) uiMapScale.setSelected("4");
	else uiMapScale.setSelected("other");
	
	// The map is smaller and it doesn't matter if the player makes it too big, so always show all options.

	if(uiScale.getSelected() == "other") {
		auto val = std::to_string(ui_scale);
		while(val.length() > 2 && val[val.length() - 1] == val[val.length() - 2]) {
			val.pop_back();
		}
		while(val.length() > 1 && (val.back() == '.' || val.back() == '0')) {
			val.pop_back();
		}
		uiScale["other"].setText("Custom: " + val);
	} else {
		uiScale["other"].hide();
	}
	if(uiMapScale.getSelected() == "other") {
		auto val = std::to_string(ui_map_scale);
		while(val.length() > 2 && val[val.length() - 1] == val[val.length() - 2]) {
			val.pop_back();
		}
		while(val.length() > 1 && (val.back() == '.' || val.back() == '0')) {
			val.pop_back();
		}
		uiMapScale["other"].setText("Custom: " + val);
	} else {
		uiMapScale["other"].hide();
	}
	
	int store_display_mode = get_int_pref("DisplayMode", 5);
	prefsDlog.runWithHelp(55, 0);
	
	// Suppress the float comparison warning.
 	// We know it's safe here - we're just comparing static values.
	#ifdef __GNUC__
	#pragma GCC diagnostic push
	#pragma GCC diagnostic ignored "-Wfloat-equal"
	#endif
	static int store_w = get_int_pref("MainWindowW", 1280), store_h = get_int_pref("MainWindowH", 720);
	if(get_int_pref("DisplayMode", 5) != store_display_mode || get_float_pref("UIScale", fallback_scale()) != ui_scale || get_ui_scale_map() != ui_map_scale
		|| get_int_pref("MainWindowW", 1280) != store_w || get_int_pref("MainWindowH", 720) != store_h)
		changed_display_mode = true;
	#ifdef __GNUC__
	#pragma GCC diagnostic pop
	#endif
}

static void put_party_stats(cDialog& me, size_t page) {
	for(short i = 0; i < 6; i++) {
		size_t pc_num = page * 6 + i;
		std::string n = util::lexical_cast<std::string>(i + 1);
		me["pc-label" + n].setText("PC #" + std::to_string(pc_num + 1));
		if(pc_num > univ.party.size()) {
			// Beyond the end of the party (and the one creatable slot)
			me["name" + n].setText("");
			me["trait" + n].hide();
			me["train" + n].hide();
			me["delete" + n].hide();
			me["pic" + n].hide();
			me["pc" + n].hide();
			continue;
		}
		if(pc_num == univ.party.size() || univ.party[pc_num].main_status == eMainStatus::ABSENT) {
			// An empty slot; when it's just past the end of the party, creating
			// a PC here grows the party.
			me["name" + n].setText("Empty.");
			me["trait" + n].hide();
			me["train" + n].hide();
			me["delete" + n].setText("Create");
			me["delete" + n].show();
			me["pic" + n].hide();
			me["pc" + n].hide();
		}
		else {
			me["name" + n].setText(univ.party[pc_num].name);
			me["trait" + n].show();
			me["train" + n].show();
			me["delete" + n].setText("Delete");
			me["delete" + n].show();
			me["pic" + n].show();
			me["pc" + n].show();
			dynamic_cast<cPict&>(me["pc" + n]).setPict(univ.party[pc_num].which_graphic);
		}
		
	}
	// Pager visibility follows the current page: the page after the last one
	// holds a single "Create" slot, which is how a party grows beyond six.
	if(page > 0)
		me["page-up"].show();
	else
		me["page-up"].hide();
	if((page + 1) * 6 <= univ.party.size())
		me["page-down"].show();
	else
		me["page-down"].hide();
	draw_startup(0);
}

static bool edit_party_event_filter(cDialog& me, std::string item_hit, eKeyMod, size_t& page) {
	if(item_hit == "done") {
		me.toast(true);
	} else if(item_hit == "help") {
		give_help(22,23,me,true);
	} else if(item_hit == "page-up" || item_hit == "page-down") {
		// The page after the last one has a single "Create" slot, for growing the party
		if(item_hit == "page-up" && page > 0) page--;
		else if(item_hit == "page-down" && (page + 1) * 6 <= univ.party.size()) page++;
		put_party_stats(me, page);
	} else {
		short slot = item_hit[item_hit.length()-1] - '1';
		short which_pc = short(page * 6 + slot);
		item_hit = item_hit.substr(0, item_hit.length() - 1);
		if(item_hit == "name") {
			if(which_pc >= univ.party.size() || univ.party[which_pc].main_status == eMainStatus::ABSENT) {
				give_help(56,0,me);
				create_pc(which_pc,&me);
				put_party_stats(me, page);
			}
			else pick_pc_name(which_pc,&me);
			put_party_stats(me, page);
		} else if(item_hit == "trait") {
			if(which_pc < univ.party.size()) pick_race_abil(&univ.party[which_pc],0,&me);
			put_party_stats(me, page);
		} else if(item_hit == "train") {
			if(which_pc < univ.party.size()) spend_xp(which_pc,0,&me);
			put_party_stats(me, page);
		} else if(item_hit == "pic") {
			if(which_pc >= univ.party.size() || univ.party[which_pc].main_status == eMainStatus::ABSENT)
				return true;
			pick_pc_graphic(which_pc,1,&me);
			put_party_stats(me, page);
		} else if(item_hit == "delete") { // Note: This button is also used for "create new PC".
			if(which_pc < univ.party.size() && univ.party[which_pc].main_status != eMainStatus::ABSENT) {
				if(cChoiceDlog("delete-pc-confirm",{"yes","no"},&me).show() == "yes")
					univ.party[which_pc].main_status = eMainStatus::ABSENT;
				put_party_stats(me, page);
			}
			else {
				give_help(56,0,me);
				create_pc(which_pc,&me);
				put_party_stats(me, page);
			}
		}
	}
	return true;
}

void edit_party() {
	set_cursor(sword_curs);
	using namespace std::placeholders;
	size_t page = 0;
	
	if(composited_dialogs()) {
		size_t selected = 0;
		auto refresh = [&selected](moddlg::cSpec& spec) {
			spec.entries.clear();
			spec.buttons.clear();
			spec.paragraphs.clear();
			spec.paragraphs.push_back("Select a character, then use the buttons below. Use + to add a party slot and - to remove the selected slot.");
			size_t n = univ.party.size();
			if(n == 0) n = 1;
			if(selected >= n) selected = n - 1;
			for(size_t i = 0; i < univ.party.size(); i++) {
				moddlg::cEntry entry;
				entry.id = "slot" + std::to_string(i + 1);
				entry.tag = fmt::format("PC #{}", i + 1);
				if(univ.party[i].main_status == eMainStatus::ABSENT) {
					entry.label = "Empty (create here)";
					entry.detail = "Press Create to build a character.";
				} else {
					entry.label = univ.party[i].name.empty() ? "Unnamed character" : univ.party[i].name;
					entry.pic = univ.party[i].which_graphic;
					entry.pic_type = PIC_PC;
					entry.detail = fmt::format("Level {}  HP {}/{}", univ.party[i].level,
						univ.party[i].cur_health, univ.party[i].max_health);
				}
				spec.entries.push_back(std::move(entry));
			}
			spec.sel = static_cast<int>(selected);

			bool empty = selected >= univ.party.size()
				|| univ.party[selected].main_status == eMainStatus::ABSENT;
			spec.buttons.push_back(mk_neutral("name", empty ? "Create" : "Rename"));
			if(!empty) {
				spec.buttons.push_back(mk_neutral("trait", "Traits"));
				spec.buttons.push_back(mk_neutral("train", "Train"));
				spec.buttons.push_back(mk_neutral("pic", "Graphic"));
				spec.buttons.push_back(mk_cancel("delete", "Delete"));
			}
			if(univ.party.size() < current_game_def().max_party_size)
				spec.buttons.push_back(mk_neutral("add", "+"));
			if(univ.party.size() > 1)
				spec.buttons.push_back(mk_neutral("remove", "-"));
			spec.buttons.push_back(mk_neutral("help", "Help"));
			spec.buttons.push_back(mk_ok("done", "Done"));
		};

		auto do_action = [&selected](const std::string& action) {
			size_t which_pc = selected;
			if(which_pc >= univ.party.size()) return;
			bool empty = univ.party[which_pc].main_status == eMainStatus::ABSENT;
			if(action == "name") {
				if(empty) {
					give_help(56, 0, true);
					create_pc(static_cast<short>(which_pc), nullptr);
				} else pick_pc_name(static_cast<short>(which_pc), nullptr);
			} else if(action == "trait") {
				pick_race_abil(&univ.party[which_pc], 0, nullptr);
			} else if(action == "train") {
				spend_xp(static_cast<short>(which_pc), 0, nullptr);
			} else if(action == "pic") {
				if(!empty) pick_pc_graphic(static_cast<short>(which_pc), 1, nullptr);
			} else if(action == "delete") {
				if(!empty) {
					if(cChoiceDlog("delete-pc-confirm", {"yes", "no"}).show() == "yes")
						univ.party[which_pc].main_status = eMainStatus::ABSENT;
				}
			}
		};

		auto erase_selected = [&selected]() {
			size_t idx = selected;
			size_t n = univ.party.size();
			if(idx >= n || n <= 1) return;
			bool empty = univ.party[idx].main_status == eMainStatus::ABSENT;
			if(!empty && cChoiceDlog("delete-pc-confirm", {"yes", "no"}).show() != "yes")
				return;
			for(size_t i = idx; i + 1 < n; i++)
				univ.party.swap_pcs(i, i + 1);
			univ.party.resize(n - 1);
			if(selected >= univ.party.size()) selected = univ.party.size() - 1;
			if(univ.cur_pc >= univ.party.size()) univ.cur_pc = univ.party.first_active_pc();
		};

		moddlg::cSpec spec;
		spec.id = "edit-party";
		spec.title = "Create/Edit Party";
		spec.pic = {7, static_cast<short>(PIC_DLOG), true};
		spec.list = true;
		spec.favourites = false;
		refresh(spec);
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
		spec.on_button = [&refresh, &do_action, &erase_selected, &selected](moddlg::cSpec& sp, const std::string& id, long) -> bool {
			if(id == "done") return false;
			if(id == "help") { give_help(22, 23, true); return true; }
			if(id == "add") {
				if(univ.party.size() < current_game_def().max_party_size) {
					size_t new_slot = univ.party.size();
					univ.party.resize(new_slot + 1);
					selected = new_slot;
				}
				refresh(sp);
				return true;
			}
			if(id == "remove") {
				erase_selected();
				refresh(sp);
				return true;
			}
			if(id == "name" || id == "trait" || id == "train" || id == "pic" || id == "delete") {
				do_action(id);
				refresh(sp);
				return true;
			}
			return false;
		};
		spec.on_alias = [&refresh, &do_action, &selected](moddlg::cSpec& sp, const std::string& id, long) -> bool {
			if(id == "page-up" || id == "page-down") return true;
			static const char* actions[] = {"name", "delete", "trait", "train", "pic"};
			for(const char* action : actions) {
				std::string prefix(action);
				if(id.rfind(prefix, 0) != 0 || id.size() <= prefix.size()) continue;
				size_t slot = std::atoi(id.substr(prefix.size()).c_str());
				if(slot == 0 || slot > univ.party.size()) return true;
				selected = slot - 1;
				do_action(action);
				refresh(sp);
				return true;
			}
			return false;
		};
		moddlg::show(spec);
		if(univ.current_pc().main_status != eMainStatus::ALIVE)
			univ.cur_pc = first_active_pc();
		ensure_pc_visible(univ.cur_pc);
		return;
	}
	
	cDialog pcDialog(*ResMgr::dialogs.get("edit-party"));
	std::vector<std::string> buttons = {"done", "help", "page-up", "page-down"};
	for(int i = 1; i <= 6; i++) {
		std::string n = util::lexical_cast<std::string>(i);
		buttons.push_back("name" + n);
		buttons.push_back("delete" + n);
		buttons.push_back("trait" + n);
		buttons.push_back("train" + n);
		buttons.push_back("pic" + n);
	}
	
	pcDialog.attachClickHandlers(std::bind(edit_party_event_filter, _1, _2, _3, std::ref(page)), buttons);
	
	put_party_stats(pcDialog, page);
	
	pcDialog.runWithHelp(22, 23);
	
	if(univ.current_pc().main_status != eMainStatus::ALIVE)
		univ.cur_pc = first_active_pc();
	ensure_pc_visible(univ.cur_pc);
}

static bool tip_of_day_event_filter(cDialog& me, std::string item_hit, short& page) {
	std::string place_str;
	
	if(item_hit == "done") {
		me.toast(true);
	} else if(item_hit == "next") {
		page++;
		if(page == ResMgr::strings.get("tips")->size() - 50)
			page = 0;
		place_str = get_str("tips",50 + page);
		me["tip"].setText(place_str);
	}
	return true;
}

void tip_of_day() {
	if(recording){
		record_action("tip_of_day", "");
	}
	using namespace std::placeholders;
	
	short page = get_ran(1,0,ResMgr::strings.get("tips")->size() - 51);
	
	set_cursor(sword_curs);
	
	if(composited_dialogs()) {
		short page = get_ran(1, 0, ResMgr::strings.get("tips")->size() - 51);
		moddlg::cSpec spec;
		spec.id = "tip-of-day";
		spec.title = "Tip of the Day";
		spec.pic = {8, static_cast<short>(PIC_DLOG), true};
		spec.paragraphs.push_back(get_str("tips", 50 + page));
		spec.toggles.push_back({"onstart", "See tips upon startup",
			get_bool_pref("GiveIntroHint", true), true});
		spec.buttons = {mk_neutral("next", "Next Tip"), mk_ok("done", "Done")};
		spec.default_btn = "done";
		spec.escape_btn = "done";
		spec.on_button = [&spec, &page](moddlg::cSpec& sp, const std::string& id, long) {
			if(id != "next") return false;
			page++;
			if(page >= ResMgr::strings.get("tips")->size() - 50) page = 0;
			sp.paragraphs.clear();
			sp.paragraphs.push_back(get_str("tips", 50 + page));
			return true;
		};
		moddlg::show(spec);
		set_pref("GiveIntroHint", spec.toggles.empty() ? true : spec.toggles.front().value);
		save_prefs();
		return;
	}
	
	cDialog tips(*ResMgr::dialogs.get("tip-of-day"));
	tips.attachClickHandlers(std::bind(tip_of_day_event_filter, _1, _2, std::ref(page)),{"done","next"});
	
	tips["tip"].setText(get_str("tips",50 + page));
	
	cLed& showAtStart = dynamic_cast<cLed&>(tips["onstart"]);
	showAtStart.setState(get_bool_pref("GiveIntroHint", true) ? led_red : led_off);
	
	tips.run();
	set_pref("GiveIntroHint", showAtStart.getState() != led_off);
	save_prefs();
	
}

static const auto scen_descr_tmpl = FMT_COMPILE(""
	"{name} v{version_major}.{version_minor}.{version_patch} - |"
	"  Difficulty: {difficulty}, Rating: {rating} |"
	"{teaser1}|"
	"{teaser2}"
);

class cChooseScenario {
	std::vector<scen_header_type> scen_headers;
public:
	cChooseScenario() {
		scen_headers = build_scen_headers();
	}
	scen_header_type run() {
		extern fs::path scenDir;
		set_cursor(sword_curs);

		moddlg::cSpec spec;
		spec.id = "pick-scenario";
		spec.title = "Start a Scenario";
		spec.fullscreen = true;
		spec.list = true;
		spec.favourites = false;
		const char* difficulty_names[] = {"Low", "Medium", "High", "Very High"};
		int selected = -1;
		bool folder_requested = false;
		bool legacy_custom_page = false;
		bool alias_selected = false;
		scen_header_type alias_scen;
		auto refresh = [&spec, this, &difficulty_names]() {
			spec.entries.clear();
			for(size_t i = 0; i < scen_headers.size(); i++) {
				const auto& header = scen_headers[i];
				if(header.file.empty()) continue;
				moddlg::cEntry entry;
				entry.id = "scen" + std::to_string(i);
				entry.label = header.name.empty() ? header.file : header.name;
				entry.detail = fmt::format("Version {}.{}.{} | {} | Rating {}",
					header.ver[0], header.ver[1], header.ver[2],
					difficulty_names[std::clamp(header.difficulty, 0, 3)], header.rating);
				entry.pic = header.intro_pic;
				entry.pic_type = PIC_SCEN;
				entry.tag = "Start";
				spec.entries.push_back(std::move(entry));
			}
			if(spec.entries.empty())
				spec.paragraphs = {"No scenarios were found. Use Folder to open the scenario directory, then press Refresh."};
			else
				spec.paragraphs = {"Choose a scenario, then press Start."};
		};
		refresh();
		moddlg::cBtn cancel;
		cancel.id = "cancel";
		cancel.label = "Cancel";
		cancel.role = moddlg::BTN_CANCEL;
		moddlg::cBtn folder;
		folder.id = "folder";
		folder.label = "Show Folder";
		folder.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn refresh_btn;
		refresh_btn.id = "refresh";
		refresh_btn.label = "Refresh";
		refresh_btn.role = moddlg::BTN_NEUTRAL;
		moddlg::cBtn start;
		start.id = "start";
		start.label = "Start";
		start.role = moddlg::BTN_OK;
		spec.buttons = {cancel, folder, refresh_btn, start};
		spec.escape_btn = "cancel";
		spec.allow_replay_end = true;
		spec.on_select = [&selected](moddlg::cSpec& sp) { selected = sp.sel; };
		spec.on_alias = [&](moddlg::cSpec& sp, const std::string& id, long) -> bool {
			if(id == "list") return true;
			if(id == "next") { legacy_custom_page = true; return true; }
			if(id == "prev") { legacy_custom_page = false; return true; }
			if(id == "core") { legacy_custom_page = false; return true; }
			std::string prefix;
			if(id.rfind("scen", 0) == 0) prefix = "scen";
			else if(id.rfind("start", 0) == 0) prefix = "start";
			else return false;
			int which = std::atoi(id.substr(prefix.size()).c_str()) - 1;
			if(!legacy_custom_page) {
				static const char* prefabs[] = {"valleydy.boes", "stealth.boes", "zakhazi.boes", "busywork.boes"};
				if(which >= 0 && which < 4) {
					fs::path path = locate_scenario(prefabs[which], true);
					if(!path.empty() && load_scenario_header(path, alias_scen)) {
						alias_selected = true;
						sp.select_closes = true;
						sp.selected_id.clear();
					}
				}
				return true;
			}
			if(which >= 0 && which < static_cast<int>(sp.entries.size())) {
				selected = which;
				sp.selected_id = sp.entries[which].id;
				sp.select_closes = true;
			}
			return true;
		};
		spec.on_button = [&selected, &folder_requested, &refresh, this](moddlg::cSpec& sp, const std::string& id, long) {
			if(id == "folder") { folder_requested = true; return false; }
			if(id == "refresh") {
				scen_headers = build_scen_headers();
				selected = -1;
				refresh();
				sp.feedback = "Scenario list refreshed.";
				return true;
			}
			if(id == "start") {
				if(selected < 0 || selected >= static_cast<int>(sp.entries.size())) {
					sp.feedback = "Choose a scenario first.";
					return true;
				}
				return false;
			}
			return false;
		};
		moddlg::show(spec);
		if(folder_requested) {
			launchURL("file://" + scenDir.string());
			return run();
		}
		if(alias_selected) return alias_scen;
		if(selected < 0 || selected >= static_cast<int>(spec.entries.size())) return scen_header_type{};
		std::string chosen_id = spec.entries[selected].id;
		size_t idx = static_cast<size_t>(std::atoi(chosen_id.substr(4).c_str()));
		if(idx >= scen_headers.size() || scen_headers[idx].file.empty()) return scen_header_type{};
		scen_header_type scen = scen_headers[idx];
		if(scen.file.empty()) {
			std::ostringstream error;
			error << "Scenario '" << scen.name << "' is missing!";
			throw error.str();
		}
		return scen;
	}
};

scen_header_type pick_a_scen() {
	// build_scen_headers() can be slow.
	cWatchCursor watch;
	cChooseScenario dlg;
	return dlg.run();
}

extern fs::path saveDir;

// When loading an autosave, store the main save filename because univ.file should be set to the
// main save. That way, manual saves overwrite the main save, not the specific autosave you choose.
fs::path store_chose_auto;



namespace {

struct modern_picker_state {
	fs::path folder;
	bool saving = false;
	std::string filename;
	fs::path selected;
	fs::path result;
	std::string feedback;
	std::vector<std::pair<fs::path, std::time_t>> files;
};

static std::string save_file_detail(fs::path file, std::time_t mtime) {
	cUniverse party_univ;
	cCustomGraphics graphics;
	load_party(file, party_univ, graphics, true);
	if(party_univ.party.load_failed)
		return "This file is corrupt and cannot be opened.";
	short level_sum = 0;
	short num_pc = 0;
	for(auto& pc : party_univ.party) {
		if(pc.main_status != eMainStatus::ABSENT) {
			level_sum += pc.level;
			++num_pc;
		}
	}
	short avg = num_pc ? static_cast<short>((level_sum + num_pc / 2) / num_pc) : 0;
	auto local = *std::localtime(&mtime);
	std::stringstream ss;
	ss << "Avg. Lv " << avg << "  |  " << std::put_time(&local, "%b %d, %Y %I:%M %p");
	if(!party_univ.party.scen_name.empty())
		ss << "  |  " << party_univ.scenario.scen_name;
	return ss.str();
}

static fs::path modern_autosave_picker(fs::path auto_folder, fs::path main_save) {
	modern_picker_state st;
	st.folder = auto_folder;
	st.files = sorted_file_mtimes(auto_folder);

	moddlg::cSpec spec;
	spec.id = "load-autosave";
	spec.title = "Autosaves for " + main_save.filename().string();
	spec.pic = {23, static_cast<short>(PIC_DLOG), true};
	spec.list = true;
	spec.favourites = false;

	for(size_t i = 0; i < st.files.size(); i++) {
		const fs::path& file = st.files[i].first;
		moddlg::cEntry entry;
		entry.id = "auto" + std::to_string(i + 1);
		entry.label = file.filename().string();
		entry.detail = save_file_detail(file, st.files[i].second);
		entry.tag = "Load";
		spec.entries.push_back(std::move(entry));
	}
	if(st.files.empty())
		spec.feedback = "No autosaves found for this save.";

	if(!st.files.empty()) {
		spec.sel = 0;
		st.selected = st.files.front().first;
	}
	spec.on_select = [&st](moddlg::cSpec& sp) {
		if(sp.sel >= 0 && sp.sel < static_cast<int>(st.files.size()))
			st.selected = st.files[sp.sel].first;
	};

	moddlg::cBtn cancel;
	cancel.id = "cancel";
	cancel.label = "Cancel";
	cancel.role = moddlg::BTN_CANCEL;
	moddlg::cBtn load;
	load.id = "load";
	load.label = "Load";
	load.role = moddlg::BTN_OK;
	spec.buttons = {cancel, load};
	spec.default_btn = "load";
	spec.escape_btn = "cancel";
	spec.on_alias = [&st, main_save](moddlg::cSpec& sp, const std::string& id, long) -> bool {
		if(id == "list") return true;
		if(id.rfind("load", 0) == 0) {
			if(replaying) {
				st.result.clear();
				sp.select_closes = true;
				sp.selected_id.clear();
				return true;
			}
			int which = std::atoi(id.substr(4).c_str()) - 1;
			if(which >= 0 && which < static_cast<int>(st.files.size())) {
				st.selected = st.files[which].first;
				store_chose_auto = main_save;
				st.result = st.selected;
				sp.select_closes = true;
				sp.selected_id.clear();
			}
			return true;
		}
		return false;
	};
	spec.on_button = [&st, main_save](moddlg::cSpec& sp, const std::string& id, long) -> bool {
		if(id == "cancel") return false;
		if(id == "load") {
			if(st.selected.empty()) {
				sp.feedback = "Select an autosave first.";
				return true;
			}
			// The next manual save goes to the main file, not the autosave.
			store_chose_auto = main_save;
			st.result = st.selected;
			return false;
		}
		return false;
	};
	moddlg::show(spec);
	return st.result;
}

static fs::path modern_file_picker(fs::path save_folder, bool saving) {
	modern_picker_state st;
	st.folder = save_folder;
	st.saving = saving;
	std::string default_name = "save";
	if(univ.party.size() > 0 && !univ.party[0].name.empty())
		default_name = univ.party[0].name;
	st.filename = default_name;

	auto mtimes = sorted_file_mtimes(save_folder);
	st.files.reserve(mtimes.size());
	for(auto& entry : mtimes)
		st.files.push_back(entry);

	moddlg::cSpec spec;
	spec.id = saving ? "save-game" : "load-game";
	spec.title = saving ? "Save Game" : "Load Game";
	spec.pic = {23, static_cast<short>(PIC_DLOG), true};
	spec.list = true;
	spec.favourites = false;

	for(size_t i = 0; i < st.files.size(); i++) {
		const fs::path& file = st.files[i].first;
		moddlg::cEntry entry;
		entry.id = std::string(saving ? "save" : "load") + std::to_string(i + 1);
		entry.label = file.filename().string();
		entry.detail = save_file_detail(file, st.files[i].second);
		entry.tag = saving ? "Overwrite" : "Load";
		if(!saving) {
			fs::path auto_folder = file;
			auto_folder.replace_extension(".auto");
			if(fs::is_directory(auto_folder)) {
				auto autos = sorted_file_mtimes(auto_folder);
				if(!autos.empty()) {
					entry.detail += fmt::format("  |  {} autosave{}", autos.size(),
						autos.size() == 1 ? "" : "s");
					if(std::difftime(st.files[i].second, autos.front().second) < 0)
						entry.detail += " (newer)";
				}
			}
		}
		spec.entries.push_back(std::move(entry));
	}
	if(st.files.empty())
		spec.feedback = saving ? "No saves yet. Type a name and press Save." : "No saves found.";

	if(saving) {
		spec.inputs.push_back({"file1-field", "File name:", default_name,
			false, 240, false});
		spec.on_input = [&st](moddlg::cSpec&, const std::string& id, const std::string& value) {
			if(id == "file1-field") st.filename = value;
		};
	}
	spec.allow_replay_end = true;

	spec.on_select = [&st, saving](moddlg::cSpec& sp) {
		if(sp.sel < 0 || sp.sel >= static_cast<int>(st.files.size())) return;
		st.selected = st.files[sp.sel].first;
		if(saving) {
			std::string name = st.selected.filename().string();
			auto dot = name.find_last_of('.');
			if(dot != std::string::npos) name = name.substr(0, dot);
			st.filename = name;
		}
	};

	spec.on_alias = [&st, saving](moddlg::cSpec& sp, const std::string& id, long) -> bool {
		if(id == "list") return true;
		if(replaying && (id.rfind("load", 0) == 0 || id.rfind("save", 0) == 0)) {
			st.result.clear();
			sp.select_closes = true;
			sp.selected_id.clear();
			return true;
		}
		if(replaying && id.rfind("auto", 0) == 0) {
			// Consume the dummy autosave-picker clicks too.
			modern_autosave_picker(st.folder, fs::path{});
			st.result.clear();
			sp.select_closes = true;
			sp.selected_id.clear();
			return true;
		}
		if(id.rfind("load", 0) == 0) {
			int which = std::atoi(id.substr(4).c_str()) - 1;
			if(which >= 0 && which < static_cast<int>(st.files.size())) {
				st.selected = st.files[which].first;
				st.result = st.selected;
				sp.select_closes = true;
				sp.selected_id.clear();
			}
			return true;
		}
		if(id.rfind("auto", 0) == 0) {
			int which = std::atoi(id.substr(4).c_str()) - 1;
			if(which >= 0 && which < static_cast<int>(st.files.size())) {
				fs::path main_save = st.files[which].first;
				fs::path auto_folder = main_save;
				auto_folder.replace_extension(".auto");
				if(fs::is_directory(auto_folder) && !sorted_file_mtimes(auto_folder).empty()) {
					fs::path autosave = modern_autosave_picker(auto_folder, main_save);
					if(!autosave.empty()) {
						st.result = autosave;
						sp.select_closes = true;
						sp.selected_id.clear();
					}
				}
			}
			return true;
		}
		if(id.rfind("save", 0) == 0 && saving) {
			std::string name = st.filename;
			if(name.empty()) return true;
			fs::path path = st.folder / name;
			if(path.extension() != ".exg") path += ".exg";
			st.result = path;
			sp.select_closes = true;
			sp.selected_id.clear();
			return true;
		}
		return false;
	};
	spec.on_button = [&st, saving](moddlg::cSpec& sp, const std::string& id, long) -> bool {
		if(id == "cancel") return false;
		if(id == "browse") {
			fs::path from_browser = nav_get_party();
			if(!from_browser.empty()) {
				st.result = from_browser;
				return false;
			}
			return true;
		}
		if(id == "save") {
			std::string name = st.filename;
			if(name.empty()) {
				sp.feedback = "Type a file name first.";
				return true;
			}
			fs::path path = st.folder / name;
			if(path.extension() != ".exg") path += ".exg";
			if(fs::exists(path)) {
				cChoiceDlog dlog("confirm-overwrite", {"save", "cancel"});
				cDialog& inner = *(dlog.operator->());
				std::string prompt = inner["prompt"].getText();
				util::replace_first(prompt, "{File}", path.filename().string());
				inner["prompt"].setText(prompt);
				if(dlog.show() != "save") return true;
			}
			st.result = path;
			return false;
		}
		if(id == "load") {
			if(st.selected.empty()) {
				sp.feedback = "Select a save first.";
				return true;
			}
			st.result = st.selected;
			return false;
		}
		if(id == "autosaves") {
			if(st.selected.empty()) {
				sp.feedback = "Select a save first.";
				return true;
			}
			fs::path auto_folder = st.selected;
			auto_folder.replace_extension(".auto");
			if(!fs::is_directory(auto_folder) || sorted_file_mtimes(auto_folder).empty()) {
				sp.feedback = "No autosaves for this save.";
				return true;
			}
			fs::path autosave = modern_autosave_picker(auto_folder, st.selected);
			if(autosave.empty()) return true;
			st.result = autosave;
			return false;
		}
		return false;
	};

	moddlg::cBtn cancel;
	cancel.id = "cancel";
	cancel.label = "Cancel";
	cancel.role = moddlg::BTN_CANCEL;
	moddlg::cBtn browse;
	browse.id = "browse";
	browse.label = "Browse...";
	browse.role = moddlg::BTN_NEUTRAL;
	moddlg::cBtn autosaves;
	autosaves.id = "autosaves";
	autosaves.label = "Autosaves";
	autosaves.role = moddlg::BTN_NEUTRAL;
	moddlg::cBtn confirm;
	confirm.id = saving ? "save" : "load";
	confirm.label = saving ? "Save" : "Load";
	confirm.role = moddlg::BTN_OK;
	if(saving)
		spec.buttons = {cancel, browse, confirm};
	else
		spec.buttons = {cancel, browse, autosaves, confirm};
	spec.default_btn = confirm.id;
	spec.escape_btn = "cancel";

	moddlg::show(spec);
	return st.result;
}

} // namespace

fs::path fancy_file_picker(bool saving) {
	if(recording){
		record_action("fancy_file_picker", bool_to_str(saving));
	}
	// TODO this is set up to be configurable, but not yet exposed in preferences.
	fs::path save_folder = get_string_pref("SaveFolder", saveDir.string());

	if(composited_dialogs())
		return modern_file_picker(save_folder, saving);

	return os_file_picker(saving);
}

fs::path run_file_picker(bool saving){
	if(has_feature_flag("file-picker-dialog", "V1") && get_bool_pref("FancyFilePicker", true)){
		store_chose_auto = "";
		return fancy_file_picker(saving);
	}

	return os_file_picker(saving);
}
