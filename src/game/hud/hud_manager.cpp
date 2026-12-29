//
//  hud_manager.cpp
//  BoE
//
//  See hud_manager.hpp. Phase 1: skeleton with real layout, drag, tabs and
//  log; content is drawn from live game state where cheap (party, items).
//

#include "hud_manager.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>
#include <vector>

#include "layout.hpp"
#include "../boe.ui.hpp"
#include "client/display.hpp"
#include "gfx/compat/ui/System.hpp"
#include "tools/winutil.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "gfx/gfxsheets.hpp"
#include "gfx/render_image.hpp"
#include "gamedef/ruleset.hpp"
#include "tools/prefs.hpp"

#include "gfx/render_shapes.hpp"
#include "gfx/render_text.hpp"
#include "../boe.global.hpp"
#include "universe/universe.hpp"

// Palette (opaque, modern dark slate with a warm accent).
static const ui::Color PANEL_BG = {24, 26, 33, 255};
static const ui::Color PANEL_BORDER = {84, 90, 106, 255};
static const ui::Color TAB_IDLE = {34, 37, 46, 255};
static const ui::Color TAB_ACTIVE = {54, 60, 76, 255};
static const ui::Color ACCENT = {198, 152, 66, 255};
static const ui::Color CONTENT_BG = {18, 20, 26, 255};
static const ui::Color TEXT_MAIN = {222, 224, 230, 255};
static const ui::Color TEXT_DIM = {140, 146, 160, 255};

static const char* TAB_LABELS[HUD_TAB_COUNT] = {"PARTY", "ITEMS", "MAP"};


// The bottom action tray mirrors the old toolbar's button set per game mode.
static bool tray_visible(int mode) {
	return mode != MODE_STARTUP && mode != MODE_RESTING
		&& mode != MODE_SHOPPING && mode != MODE_TALKING;
}

// During explicit target selection the map should own the whole window.
static bool hud_hidden_while_targeting(int mode) {
	switch(mode) {
		case MODE_TOWN_TARGET:
		case MODE_SPELL_TARGET:
		case MODE_FIRING:
		case MODE_THROWING:
		case MODE_FANCY_TARGET:
			return true;
		default:
			return false;
	}
}

struct TrayItem {
	eToolbarButton btn;
	rectangle rect;
};

struct TrayLayout {
	std::vector<TrayItem> items;
	std::vector<int> separators;
};

static std::vector<std::vector<eToolbarButton>> tray_groups(int mode) {
	if((mode >= MODE_COMBAT && mode < MODE_TALKING) || mode == MODE_LOOK_COMBAT)
		return {
			{TOOLBAR_MAGE, TOOLBAR_PRIEST},
			{TOOLBAR_LOOK, TOOLBAR_SHIELD, TOOLBAR_BAG},
			{TOOLBAR_WAIT, TOOLBAR_SHOOT, TOOLBAR_END, TOOLBAR_ACT},
		};
	if((mode > MODE_OUTDOORS && mode < MODE_COMBAT) || mode == MODE_LOOK_TOWN)
		return {
			{TOOLBAR_MAGE, TOOLBAR_PRIEST},
			{TOOLBAR_LOOK, TOOLBAR_TALK, TOOLBAR_HAND, TOOLBAR_USE},
			{TOOLBAR_MAP, TOOLBAR_SWORD},
		};
	if(mode == MODE_OUTDOORS || mode == MODE_LOOK_OUTDOORS)
		return {
			{TOOLBAR_MAGE, TOOLBAR_PRIEST},
			{TOOLBAR_LOOK, TOOLBAR_CAMP},
			{TOOLBAR_SCROLL, TOOLBAR_SAVE, TOOLBAR_LOAD},
		};
	return {};
}

static const char* tray_label(eToolbarButton btn) {
	switch(btn) {
		case TOOLBAR_MAGE: return "Mage";
		case TOOLBAR_PRIEST: return "Priest";
		case TOOLBAR_LOOK: return "Look";
		case TOOLBAR_CAMP: return "Camp";
		case TOOLBAR_SCROLL: return "Map";
		case TOOLBAR_SAVE: return "Save";
		case TOOLBAR_SHIELD: return "Parry";
		case TOOLBAR_BAG: return "Items";
		case TOOLBAR_TALK: return "Talk";
		case TOOLBAR_HAND: return "Get";
		case TOOLBAR_SWORD: return "Fight";
		case TOOLBAR_LOAD: return "Load";
		case TOOLBAR_WAIT: return "Wait";
		case TOOLBAR_END: return "End";
		case TOOLBAR_SHOOT: return "Fire";
		case TOOLBAR_ACT: return "Act";
		case TOOLBAR_USE: return "Use";
		case TOOLBAR_MAP: return "Map";
		case TOOLBAR_CANCEL: return "Back";
		default: return "";
	}
}

// Lay out the command groups on one fixed-size slot grid. The grid is sized
// for the nine combat actions, so starting/ending combat never rescales it;
// non-combat modes simply leave unused slots on the right.
static TrayLayout tray_layout(const rectangle& tray, int mode) {
	const int PAD = 10, GAP = 4, GROUP_GAP = 14, TRAY_SLOTS = 9;
	TrayLayout out;
	std::vector<std::vector<eToolbarButton>> groups = tray_groups(mode);
	if(groups.empty()) return out;
	int w = (tray.width() - 2 * PAD - (TRAY_SLOTS - 3) * GAP - 2 * GROUP_GAP) / TRAY_SLOTS;
	int left = tray.left + PAD;
	for(size_t g = 0; g < groups.size(); g++) {
		for(size_t i = 0; i < groups[g].size(); i++) {
			rectangle r = {tray.top + 8, left, tray.bottom - 8, left + w};
			out.items.push_back({groups[g][i], r});
			left += w;
			if(i + 1 < groups[g].size())
				left += GAP;
		}
		if(g + 1 < groups.size()) {
			left += GROUP_GAP;
			out.separators.push_back(left - GROUP_GAP / 2);
		}
	}
	return out;
}

// Vector recreations of the original game icons. Save is a quill on parchment,
// Load is a scroll, and Fight is crossed swords so the meanings stay recognisable.
static const char* toolbar_icon_name(eToolbarButton btn) {
	switch(btn) {
		case TOOLBAR_MAGE: return "action/action-mage";
		case TOOLBAR_PRIEST: return "action/action-priest";
		case TOOLBAR_LOOK: return "action/action-look";
		case TOOLBAR_CAMP: return "action/action-camp";
		case TOOLBAR_SCROLL: return "action/action-map";
		case TOOLBAR_SAVE: return "action/action-save";
		case TOOLBAR_SHIELD: return "action/action-parry";
		case TOOLBAR_BAG: return "action/action-items";
		case TOOLBAR_TALK: return "action/action-talk";
		case TOOLBAR_HAND: return "action/action-get";
		case TOOLBAR_SWORD: return "action/action-fight";
		case TOOLBAR_LOAD: return "action/action-load";
		case TOOLBAR_USE: return "action/action-use";
		case TOOLBAR_MAP: return "action/action-map";
		default: return "";
	}
}

static bool toolbar_has_icon(eToolbarButton btn) {
	return toolbar_icon_name(btn)[0] != '\0';
}

static void draw_toolbar_icon(ui::RenderTarget& targ, rectangle dest, eToolbarButton btn) {
	const char* name = toolbar_icon_name(btn);
	if(!name || !*name) return;
	ui::Texture& tex = *ResMgr::graphics.get(name);
	tex.setSmooth(true);
	rect_draw_some_item(tex, rectangle(tex), targ, dest, ui::BlendAlpha);
}

// win_draw_string draws text roughly one line ABOVE the requested rect (the
// "fj" adjust quirk). HUD text rects add TEXT_TOP_PAD so text lands where the
// layout says instead of riding up into the tab strip.
static const int TEXT_TOP_PAD = 10;

// The Items tab mirrors the Party tab's character rows on the left, puts the
// selected PC's item rows to their right, and anchors a four-action bar at the
// bottom. Both tabs use the same row metrics so the character icons line up.
static const int PARTY_ROW_TOP = 24;    // first row, below the Party header
static const int PARTY_ROW_PITCH = 24;  // matches the Party tab's row advance
static const int ITEM_ROW_H = 22;
static const int ITEM_ICON_SIZE = 18;
static const int ACTION_BAR_H = 34;
static const int SCROLLBAR_W = 6;
static const int CHAR_COL_W = 20;
static const int ITEM_LIST_X = 22;

extern cCustomGraphics spec_scen_g;

struct ItemsGeometry {
	rectangle body;       // item rows, between the title and action bar
	rectangle rail;       // character icons, aligned with the Party tab
	rectangle list;       // item names, excluding the scrollbar
	rectangle action_bar; // fixed bottom action strip
	rectangle scrollbar;
	int visible_rows = 1;
};

static ItemsGeometry items_geometry(const rectangle& content) {
	ItemsGeometry g;
	g.action_bar = {content.bottom - ACTION_BAR_H, content.left, content.bottom, content.right};
	g.body = {content.top + PARTY_ROW_TOP, content.left,
		g.action_bar.top - 6, content.right};
	g.rail = {g.body.top, content.left, g.body.bottom, content.left + CHAR_COL_W};
	g.list = {g.body.top, content.left + ITEM_LIST_X, g.body.bottom,
		content.right - SCROLLBAR_W - 4};
	g.scrollbar = {g.body.top, content.right - SCROLLBAR_W, g.body.bottom, content.right};
	g.visible_rows = std::max(1, g.list.height() / ITEM_ROW_H);
	return g;
}

// Occupied item slots, in display order. We keep the real slot index so action
// callbacks always address the item the player clicked, even as items move.
static std::vector<int> occupied_items(const cPlayer& pc) {
	std::vector<int> slots;
	for(int i = 0; i < cPlayer::INVENTORY_SIZE && i < int(pc.items.size()); i++)
		if(pc.items[i].variety != eItemType::NO_ITEM)
			slots.push_back(i);
	return slots;
}

static rectangle pc_icon_rect(const rectangle& content, int row) {
	int row_top = content.top + PARTY_ROW_TOP + row * PARTY_ROW_PITCH;
	return {row_top - 12, content.left, row_top + 8, content.left + 15};
}

static rectangle pc_hit_rect(const rectangle& content, int row) {
	int row_top = content.top + PARTY_ROW_TOP + row * PARTY_ROW_PITCH;
	return {row_top - 14, content.left, row_top + 10, content.left + CHAR_COL_W};
}

static std::vector<int> present_party_indices() {
	std::vector<int> present;
	for(size_t i = 0; i < univ.party.size(); i++)
		if(univ.party[i].main_status != eMainStatus::ABSENT)
			present.push_back(static_cast<int>(i));
	return present;
}

static rectangle pc_row_hit_rect(const rectangle& content, int row) {
	int row_top = content.top + PARTY_ROW_TOP + row * PARTY_ROW_PITCH;
	return {row_top - 14, content.left, row_top + 10, content.right};
}

// One hit slot per party member that is actually present, in Party-tab order.
static std::vector<std::pair<int, rectangle>> character_icon_rects(const rectangle& content) {
	std::vector<std::pair<int, rectangle>> rects;
	int row = 0;
	for(int idx : present_party_indices()) {
		rects.push_back({idx, pc_hit_rect(content, row)});
		row++;
	}
	return rects;
}

static bool item_action_enabled(int action, const cItem& item, bool pc_alive) {
	switch(action) {
		case HUD_ITEM_USE:
			return pc_alive && item.can_use() && (!item.rechargeable || item.charges > 0);
		case HUD_ITEM_EQUIP:
		case HUD_ITEM_GIVE:
		case HUD_ITEM_DROP:
			return pc_alive;
		case HUD_ITEM_IDENTIFY:
			return true; // becomes Info once the item is identified
		case HUD_ITEM_INFO:
			return true;
		default:
			return false;
	}
}

static const char* item_action_label(int action, const cItem& item) {
	switch(action) {
		case HUD_ITEM_USE: return "Use";
		case HUD_ITEM_EQUIP: return "Equip";
		case HUD_ITEM_GIVE: return "Give";
		case HUD_ITEM_DROP: return "Drop";
		case HUD_ITEM_IDENTIFY: return item.ident ? "Info" : "Identify";
		case HUD_ITEM_INFO: return "Info";
		default: return "";
	}
}

// Buttons keep their labels before an item is selected; they're just disabled.
static const char* item_action_name(int action) {
	switch(action) {
		case HUD_ITEM_USE: return "Use";
		case HUD_ITEM_EQUIP: return "Equip";
		case HUD_ITEM_GIVE: return "Give";
		case HUD_ITEM_DROP: return "Drop";
		case HUD_ITEM_IDENTIFY: return "Identify";
		case HUD_ITEM_INFO: return "Info";
		default: return "";
	}
}

// The four fixed action-bar buttons. The identify slot is labelled Info once
// the item is identified.
static const int ACTION_BUTTONS[] = {HUD_ITEM_USE, HUD_ITEM_GIVE, HUD_ITEM_DROP, HUD_ITEM_IDENTIFY};
static const int ACTION_BUTTON_COUNT = 4;

static rectangle bottom_action_bar(const rectangle& content) {
	return {content.bottom - ACTION_BAR_H, content.left, content.bottom, content.right};
}

static rectangle action_button_rect_in(const rectangle& bar, int i, int count) {
	const int PAD = 8, GAP = 6;
	int w = (bar.width() - 2 * PAD - (count - 1) * GAP) / count;
	return {bar.top + 4, bar.left + PAD + i * (w + GAP),
		bar.bottom - 4, bar.left + PAD + i * (w + GAP) + w};
}

static rectangle action_button_rect(const ItemsGeometry& g, int i) {
	return action_button_rect_in(g.action_bar, i, ACTION_BUTTON_COUNT);
}

struct MapGeometry {
	rectangle map;
	rectangle action_bar;
};

static MapGeometry map_geometry(const rectangle& content) {
	MapGeometry g;
	g.action_bar = {content.bottom - ACTION_BAR_H, content.left, content.bottom, content.right};
	g.map = {content.top, content.left, g.action_bar.top - 6, content.right};
	return g;
}

static rectangle scrollbar_thumb(const ItemsGeometry& g, int total, int scroll) {
	if(total <= g.visible_rows) return {};
	int track_h = g.scrollbar.height();
	int thumb_h = std::max(24, track_h * g.visible_rows / std::max(1, total));
	int max_scroll = total - g.visible_rows;
	int avail = track_h - thumb_h;
	int y = g.scrollbar.top + (max_scroll > 0 ? avail * scroll / max_scroll : 0);
	return {y, g.scrollbar.left, y + thumb_h, g.scrollbar.right};
}

static int scroll_from_pointer(const ItemsGeometry& g, int pointer_y, int total) {
	if(total <= g.visible_rows) return 0;
	int track_h = g.scrollbar.height();
	int thumb_h = std::max(24, track_h * g.visible_rows / std::max(1, total));
	int avail = track_h - thumb_h;
	if(avail <= 0) return 0;
	int rel = std::clamp(pointer_y - g.scrollbar.top - thumb_h / 2, 0, avail);
	return rel * (total - g.visible_rows) / avail;
}

static const int CONTEXT_ROW_H = 24;
static rectangle context_menu_rect(location at, const rectangle& content) {
	int w = 132, h = CONTEXT_ROW_H * ACTION_BUTTON_COUNT + 8;
	int x = std::clamp(at.x, content.left + 4, content.right - w - 4);
	int y = std::clamp(at.y, content.top + 4, content.bottom - h - 4);
	return {y, x, y + h, x + w};
}

// Draw a party member's icon, honouring the three source sheets a PC can use.
static void draw_pc_icon(ui::RenderTarget& targ, rectangle dest, pic_num_t pic) {
	std::shared_ptr<const ui::Texture> from_gw;
	rectangle from_rect = {0, 0, 36, 28};
	if(pic >= 1000) {
		graf_pos_ref(from_gw, from_rect) = spec_scen_g.find_graphic(pic % 1000, pic >= 10000);
	} else if(pic >= 100) {
		// A PC using a monster template: take the 1x1 standing frame from
		// the left-facing pose (the same maths as get_monster_template_rect,
		// inlined because boe_test does not link the game draw code).
		pic_num_t need_pic = pic - 100;
		pic_num_t frame = (m_pic_index[need_pic].i) % 20;
		from_rect = calc_rect(2 * (frame / 10) + 1, frame % 10);
		int which_sheet = m_pic_index[need_pic].i / 20;
		from_gw = &ResMgr::graphics.get("monst" + std::to_string(1 + which_sheet));
	} else {
		from_rect = calc_rect(2 * (pic / 8), pic % 8);
		from_gw = &ResMgr::graphics.get(current_ruleset().icon_sheet);
	}
	rect_draw_some_item(*from_gw, from_rect, targ, dest, ui::BlendAlpha);
}

// Up/down buttons use a filled triangle built from horizontal primitives.
static void draw_arrow_symbol(ui::RenderTarget& targ, const rectangle& br, bool up, ui::Color colour) {
	int cx = (br.left + br.right) / 2;
	int top = br.top + (br.height() - 10) / 2;
	for(int row = 0; row < 10; row++) {
		int w = 1 + (up ? row : 9 - row) * 2;
		int y = top + row;
		fill_rect(targ, {y, cx - w / 2, y + 1, cx + (w + 1) / 2}, colour);
	}
}

// Draw an inventory item's 18x18 icon, matching the old inventory panel's
// tinyobj / scenario-graphic handling.
static void draw_item_icon(ui::RenderTarget& targ, rectangle dest, short graphic) {
	std::shared_ptr<const ui::Texture> from_gw;
	rectangle from_rect = {0, 0, 18, 18};
	if(graphic >= 10000) {
		graf_pos_ref(from_gw, from_rect) = spec_scen_g.find_graphic(graphic - 10000, true);
	} else if(graphic >= 1000) {
		graf_pos_ref(from_gw, from_rect) = spec_scen_g.find_graphic(graphic - 1000);
	} else {
		from_gw = &ResMgr::graphics.get("tinyobj");
		from_rect.offset((graphic % 10) * 18, (graphic / 10) * 18);
	}
	rect_draw_some_item(*from_gw, from_rect, targ, dest, ui::BlendAlpha);
}

cHudManager& cHudManager::get() {
	static cHudManager instance;
	return instance;
}

cHudManager& hud() {
	return cHudManager::get();
}

ui::Clock& cHudManager::press_clock() {
	static ui::Clock clock;
	return clock;
}

// A drag offset, clamped so that one panel stays inside the window.
static location clamped_offset(const location& raw, const rectangle& def) {
	ui::Vector2u win = display().size();
	int min_x = -def.left;
	int max_x = win.x - def.width() - def.left;
	int min_y = -def.top;
	int max_y = win.y - def.height() - def.top;
	return location(
		std::clamp(raw.x, std::min(min_x, max_x), std::max(min_x, max_x)),
		std::clamp(raw.y, std::min(min_y, max_y), std::max(min_y, max_y)));
}

rectangle cHudManager::panel_rect() const {
	cHudLayout lay = cHudLayout::compute(display().size().x, display().size().y);
	location off = clamped_offset(panel_offset, lay.tab_panel);
	rectangle r = lay.tab_panel;
	r.offset(off.x, off.y);
	return r;
}

rectangle cHudManager::log_rect() const {
	cHudLayout lay = cHudLayout::compute(display().size().x, display().size().y);
	location off = clamped_offset(log_offset, lay.log);
	rectangle r = lay.log;
	r.offset(off.x, off.y);
	return r;
}

rectangle cHudManager::tray_rect() const {
	cHudLayout lay = cHudLayout::compute(display().size().x, display().size().y);
	location off = clamped_offset(tray_offset, lay.tray);
	rectangle r = lay.tray;
	r.offset(off.x, off.y);
	return r;
}

rectangle cHudManager::stat_bar_rect() const {
	rectangle panel = panel_rect();
	return {panel.top, panel.left, panel.top + cHudLayout::STAT_BAR_HEIGHT, panel.right};
}

rectangle cHudManager::tab_strip_rect() const {
	rectangle panel = panel_rect();
	return {panel.top + cHudLayout::STAT_BAR_HEIGHT, panel.left,
		panel.top + cHudLayout::STAT_BAR_HEIGHT + cHudLayout::TAB_STRIP_HEIGHT, panel.right};
}

rectangle cHudManager::tab_rect(int tab) const {
	rectangle strip = tab_strip_rect();
	int w = strip.width() / HUD_TAB_COUNT;
	return {strip.top, strip.left + tab * w, strip.bottom, strip.left + (tab + 1) * w};
}

rectangle cHudManager::content_rect() const {
	rectangle panel = panel_rect();
	rectangle strip = tab_strip_rect();
	return {strip.bottom + 8 + TEXT_TOP_PAD, panel.left + 6, panel.bottom - 6, panel.right - 6};
}

int cHudManager::viewed_items_pc() const {
	if(items_pc >= 0 && univ.party.valid_index(items_pc)
		&& univ.party[items_pc].main_status != eMainStatus::ABSENT)
		return items_pc;
	if(univ.party.valid_index(univ.cur_pc)
		&& univ.party[univ.cur_pc].main_status != eMainStatus::ABSENT)
		return univ.cur_pc;
	for(size_t i = 0; i < univ.party.size(); i++)
		if(univ.party[i].main_status != eMainStatus::ABSENT)
			return static_cast<int>(i);
	return -1;
}

int cHudManager::character_icon_at(location p) const {
	if(active_tab != TAB_ITEMS) return -1;
	rectangle content = content_rect();
	for(auto& entry : character_icon_rects(content))
		if(p.in(entry.second))
			return entry.first;
	return -1;
}

void cHudManager::queue_action(int action, int pc, int slot, int target) {
	pending_action = action;
	pending_pc = pc;
	pending_slot = slot;
	pending_target = target;
}

bool cHudManager::take_pending_action(int& action, int& pc, int& slot, int& target) {
	if(pending_action == HUD_ITEM_NONE)
		return false;
	action = pending_action;
	pc = pending_pc;
	slot = pending_slot;
	target = pending_target;
	pending_action = HUD_ITEM_NONE;
	pending_pc = pending_slot = pending_target = -1;
	return true;
}

bool cHudManager::handle_cancel() {
	if(!context_open && !give_mode)
		return false;
	context_open = false;
	give_mode = false;
	give_source_pc = give_source_slot = -1;
	return true;
}

bool cHudManager::over_hud(location p) const {
	if(hud_hidden_while_targeting(game_mode))
		return false;
	if(p.in(panel_rect()) || p.in(log_rect()))
		return true;
	if(tray_visible(game_mode) && p.in(tray_rect()))
		return true;
	return false;
}

void cHudManager::save_positions() {
	set_pref("HUDPanelX", panel_offset.x);
	set_pref("HUDPanelY", panel_offset.y);
	set_pref("HUDLogX", log_offset.x);
	set_pref("HUDLogY", log_offset.y);
	set_pref("HUDTrayX", tray_offset.x);
	set_pref("HUDTrayY", tray_offset.y);
}

void cHudManager::load_positions() {
	panel_offset = {get_int_pref("HUDPanelX", 0), get_int_pref("HUDPanelY", 0)};
	log_offset = {get_int_pref("HUDLogX", 0), get_int_pref("HUDLogY", 0)};
	tray_offset = {get_int_pref("HUDTrayX", 0), get_int_pref("HUDTrayY", 0)};
}


bool cHudManager::handle_scroll(int delta, location p) {
	if(hud_hidden_while_targeting(game_mode))
		return false;
	rectangle panel = panel_rect();
	if(!p.in(panel))
		return false;
	if(active_tab != TAB_ITEMS)
		return true; // the wheel belongs to the panel, not the map underneath
	int viewed = viewed_items_pc();
	if(viewed < 0)
		return true;
	ItemsGeometry g = items_geometry(content_rect());
	int total = static_cast<int>(occupied_items(univ.party[viewed]).size());
	int max_scroll = std::max(0, total - g.visible_rows);
	item_scroll = std::clamp(item_scroll - delta, 0, max_scroll);
	return true;
}

void cHudManager::draw(ui::RenderTarget& targ) {
	if(hud_hidden_while_targeting(game_mode))
		return;
	// The HUD is always window-space, regardless of what the caller was drawing.
	display().use_native_view();
	rectangle panel = panel_rect();
	rectangle logr = log_rect();
	
	if(std::getenv("BOE_DEBUG_HUD"))
		std::fprintf(stderr, "HUD draw panel=%d,%d-%d,%d log=%d,%d-%d,%d win=%ux%u\n",
			panel.top, panel.left, panel.bottom, panel.right,
			logr.top, logr.left, logr.bottom, logr.right,
			display().size().x, display().size().y);
	
	// --- Tabbed panel ---
	fill_rect(targ, panel, PANEL_BG);
	frame_rect(targ, panel, PANEL_BORDER);

	// --- Stat bar (food/gold/day), above the tabs — each with an icon ---
	rectangle stats_bar = stat_bar_rect();
	fill_rect(targ, stats_bar, CONTENT_BG);
	rectangle bar_line = {stats_bar.bottom, stats_bar.left, stats_bar.bottom + 1, stats_bar.right};
	fill_rect(targ, bar_line, PANEL_BORDER);
	TextStyle bar_style;
	bar_style.font = FONT_BOLD;
	bar_style.colour = TEXT_MAIN;
	bar_style.pointSize = 11;
	bar_style.lineHeight = 13;
	// Icons: bread (tinyobj 72), gold coins (tinyobj 56), light bulb
	// (staticons 18). Each icon starts on the same left edge as the tab below.
	const int BAR_ICON_Y = stats_bar.top + 3;
	const int BAR_ICON_H = 18;
	int col_x[HUD_TAB_COUNT];
	for(int i = 0; i < HUD_TAB_COUNT; i++)
		col_x[i] = tab_rect(i).left;
	{
		// bread
		rectangle src = {0, 0, 18, 18};
		src.offset(2 * 18, 7 * 18);  // tinyobj cell (row 7, col 2): bread and meat
		rectangle dst = {BAR_ICON_Y, col_x[0], BAR_ICON_Y + BAR_ICON_H, col_x[0] + 16};
		rect_draw_some_item(*ResMgr::graphics.get("tinyobj"), src, targ, dst, ui::BlendAlpha);
		// gold coins
		src = {0, 0, 18, 18};
		src.offset(6 * 18, 5 * 18);  // tinyobj cell (row 5, col 6): gold
		dst = {BAR_ICON_Y, col_x[1], BAR_ICON_Y + BAR_ICON_H, col_x[1] + 16};
		rect_draw_some_item(*ResMgr::graphics.get("tinyobj"), src, targ, dst, ui::BlendAlpha);
		// day: light bulb from the status icons (12x12 cell, code 18)
		dst = {BAR_ICON_Y + 3, col_x[2], BAR_ICON_Y + BAR_ICON_H - 3, col_x[2] + 12};
		rectangle bulb = {0, 0, 12, 12};
		bulb.offset(12 * (18 % 3), 12 * (18 / 3));
		rect_draw_some_item(*ResMgr::graphics.get("staticons"), bulb, targ, dst, ui::BlendAlpha);
	}
	std::string food_s = "Food: " + std::to_string(univ.party.food);
	std::string gold_s = "Gold: " + std::to_string(univ.party.gold);
	std::string day_s = "Day: " + std::to_string(univ.party.calc_day());
	rectangle f_r = {stats_bar.top + 5 + TEXT_TOP_PAD, col_x[0] + 20,
		stats_bar.top + 5 + TEXT_TOP_PAD + 14, tab_rect(0).right - 6};
	rectangle g_r = {stats_bar.top + 5 + TEXT_TOP_PAD, col_x[1] + 20,
		stats_bar.top + 5 + TEXT_TOP_PAD + 14, tab_rect(1).right - 6};
	rectangle d_r = {stats_bar.top + 5 + TEXT_TOP_PAD, col_x[2] + 20,
		stats_bar.top + 5 + TEXT_TOP_PAD + 14, tab_rect(2).right - 6};
	win_draw_string(targ, f_r, food_s, eTextMode::ELLIPSIS, bar_style);
	win_draw_string(targ, g_r, gold_s, eTextMode::ELLIPSIS, bar_style);
	win_draw_string(targ, d_r, day_s, eTextMode::ELLIPSIS, bar_style);
	
	// Tab strip
	rectangle strip = tab_strip_rect();
	fill_rect(targ, strip, TAB_IDLE);
	for(int i = 0; i < HUD_TAB_COUNT; i++) {
		rectangle tr = tab_rect(i);
		// label rect: vertically centred, with TEXT_TOP_PAD for the quirk
		rectangle label = {strip.top + 8 + TEXT_TOP_PAD, tr.left, strip.top + 8 + TEXT_TOP_PAD + 16, tr.right};
		if(i == active_tab) {
			fill_rect(targ, tr, TAB_ACTIVE);
			// Accent underline on the active tab
			rectangle underline = {tr.bottom - 3, tr.left, tr.bottom, tr.right};
			fill_rect(targ, underline, ACCENT);
		}
		if(i > 0) {
			// Thin separator between tabs
			rectangle sep = {tr.top + 4, tr.left, tr.bottom - 4, tr.left + 1};
			fill_rect(targ, sep, PANEL_BORDER);
		}
		TextStyle style;
		style.font = FONT_BOLD;
		style.colour = (i == active_tab) ? TEXT_MAIN : TEXT_DIM;
		style.pointSize = 12;
		style.lineHeight = 14;
		win_draw_string(targ, label, TAB_LABELS[i], eTextMode::LEFT_TOP, style);
	}
	// Line under the whole strip
	rectangle strip_line = {strip.bottom, panel.left, strip.bottom + 1, panel.right};
	fill_rect(targ, strip_line, PANEL_BORDER);
	
	// Content area
	rectangle content = content_rect();
	fill_rect(targ, {strip.bottom + 1, panel.left, panel.bottom, panel.right}, CONTENT_BG);
	
	TextStyle style;
	style.font = FONT_PLAIN;
	style.colour = TEXT_MAIN;
	style.pointSize = 12;
	style.lineHeight = 20;
	
	if(active_tab == TAB_PARTY) {
		std::vector<int> party_order = present_party_indices();
		bool selection_ok = std::find(party_order.begin(), party_order.end(), selected_party_pc) != party_order.end();
		if(!selection_ok) {
			if(std::find(party_order.begin(), party_order.end(), int(univ.cur_pc)) != party_order.end())
				selected_party_pc = univ.cur_pc;
			else
				selected_party_pc = party_order.empty() ? -1 : party_order.front();
		}
		rectangle party_bar = bottom_action_bar(content);
		rectangle party_body = content;
		party_body.bottom = party_bar.top - 6;

		// Fixed columns: name, then HP and SP each at their own left edge, so
		// a longer number can never push the next column over.
		const int COL_HP = 150, COL_SP = 240, COL_W = 85;
		// Header row so the columns mean something.
		TextStyle head_style = style;
		head_style.colour = TEXT_DIM;
		head_style.font = FONT_BOLD;
		rectangle hrow = content;
		rectangle h_name = hrow; h_name.left += 20; h_name.right = h_name.left + COL_HP - 28;
		rectangle h_hp = hrow; h_hp.left = content.left + COL_HP; h_hp.right = h_hp.left + COL_W;
		rectangle h_sp = hrow; h_sp.left = content.left + COL_SP; h_sp.right = h_sp.left + COL_W;
		win_draw_string(targ, h_name, "Name", eTextMode::ELLIPSIS, head_style);
		win_draw_string(targ, h_hp, "HP", eTextMode::ELLIPSIS, head_style);
		win_draw_string(targ, h_sp, "SP", eTextMode::ELLIPSIS, head_style);
		// underline the header
		rectangle hline = {content.top + 8, content.left,
			content.top + 9, content.right};
		fill_rect(targ, hline, PANEL_BORDER);
		rectangle row = content;
		row.top += PARTY_ROW_TOP;
		row.bottom = row.top + style.lineHeight;
		for(size_t i = 0; i < univ.party.size(); i++) {
			if(row.top + PARTY_ROW_PITCH > party_body.bottom + 4) break;
			const cPlayer& pc = univ.party[i];
			if(pc.main_status == eMainStatus::ABSENT) continue;
			if(int(i) == selected_party_pc) {
				rectangle sel = {row.top - 10, content.left, row.top + 12, content.right};
				fill_rect(targ, sel, TAB_ACTIVE);
				fill_rect(targ, {sel.top, sel.left, sel.bottom, sel.left + 2}, ACCENT);
			}
			// Character icon (28x36 sheet cell) scaled into the row.
			rectangle icon_r = row;
			icon_r.top -= 12;
			icon_r.right = icon_r.left + 15;
			icon_r.bottom = icon_r.top + 20;
			draw_pc_icon(targ, icon_r, pc.which_graphic);
			rectangle name_r = row;
			name_r.left += 20;
			name_r.right = name_r.left + COL_HP - 28;
			win_draw_string(targ, name_r, pc.name, eTextMode::ELLIPSIS, style);
			TextStyle stat_style = style;
			stat_style.colour = TEXT_DIM;
			rectangle hp_r = row, sp_r = row;
			hp_r.left = content.left + COL_HP; hp_r.right = hp_r.left + COL_W;
			sp_r.left = content.left + COL_SP; sp_r.right = sp_r.left + COL_W;
			if(pc.is_alive()) {
				std::string hp = std::to_string(pc.cur_health) + "/" + std::to_string(pc.max_health);
				std::string sp = std::to_string(pc.cur_sp) + "/" + std::to_string(pc.max_sp);
				win_draw_string(targ, hp_r, hp, eTextMode::ELLIPSIS, stat_style);
				win_draw_string(targ, sp_r, sp, eTextMode::ELLIPSIS, stat_style);
			} else {
				TextStyle dead_style = style;
				dead_style.colour = {200, 70, 70, 255};
				win_draw_string(targ, hp_r, "DEAD", eTextMode::ELLIPSIS, dead_style);
			}
			row.top += PARTY_ROW_PITCH;
			row.bottom += PARTY_ROW_PITCH;
		}

		// Bottom party actions: navigate the selection, info sheet, swap places.
		fill_rect(targ, party_bar, PANEL_BG);
		fill_rect(targ, {party_bar.top, party_bar.left, party_bar.top + 1, party_bar.right}, PANEL_BORDER);
		static const int PARTY_ACTION_COUNT = 4;
		static const char* PARTY_LABELS[] = {"", "", "Stats", "Train"};
		int selected_index = -1;
		for(size_t i = 0; i < party_order.size(); i++)
			if(party_order[i] == selected_party_pc)
				selected_index = static_cast<int>(i);
		TextStyle party_action_style = style;
		party_action_style.font = FONT_BOLD;
		party_action_style.pointSize = 11;
		party_action_style.lineHeight = 13;
		for(int i = 0; i < PARTY_ACTION_COUNT; i++) {
			bool enabled = false;
			switch(i) {
				case 0: enabled = selected_index > 0; break;
				case 1: enabled = selected_index >= 0 && selected_index + 1 < int(party_order.size()); break;
				case 2: enabled = selected_party_pc >= 0; break;
				case 3: enabled = selected_party_pc >= 0; break;
			}
			rectangle br = action_button_rect_in(party_bar, i, PARTY_ACTION_COUNT);
			fill_rect(targ, br, enabled ? TAB_IDLE : CONTENT_BG);
			frame_rect(targ, br, enabled ? PANEL_BORDER : ui::Color{50, 54, 64, 255});
			TextStyle btn_style = party_action_style;
			btn_style.colour = enabled ? TEXT_MAIN : TEXT_DIM;
			if(i == 0 || i == 1)
				draw_arrow_symbol(targ, br, i == 0, btn_style.colour);
			else {
				// win_draw_string's CENTRE mode sits a few pixels high in the
				// button; nudge the rect so the label is truly middle-centred.
				rectangle label = br;
				label.offset(0, 5);
				win_draw_string(targ, label, PARTY_LABELS[i], eTextMode::CENTRE, btn_style);
			}
		}
	} else if(active_tab == TAB_ITEMS) {
		int viewed = viewed_items_pc();
		if(viewed != shown_items_pc) {
			shown_items_pc = viewed;
			selected_item = -1;
			item_scroll = 0;
			give_mode = false;
			context_open = false;
		}
		if(viewed < 0) {
			TextStyle empty_style = style;
			empty_style.colour = TEXT_DIM;
			win_draw_string(targ, content, "No party members", eTextMode::ELLIPSIS, empty_style);
		} else {
			const cPlayer& pc = univ.party[viewed];
			ItemsGeometry g = items_geometry(content);
			std::vector<int> slots = occupied_items(pc);
			int total = static_cast<int>(slots.size());
			int max_scroll = std::max(0, total - g.visible_rows);
			item_scroll = std::clamp(item_scroll, 0, max_scroll);
			if(selected_item >= 0 && (selected_item >= int(pc.items.size())
				|| pc.items[selected_item].variety == eItemType::NO_ITEM))
				selected_item = -1;

			// Title over the item list, to the right of the character rail.
			rectangle title = {content.top, content.left + ITEM_LIST_X, g.body.top, g.list.right};
			win_draw_string(targ, title, pc.name + " inventory:", eTextMode::ELLIPSIS, style);

			// Character rail: exactly the Party tab's icon size and row spacing.
			for(auto& entry : character_icon_rects(content)) {
				int idx = entry.first;
				rectangle hit = entry.second;
				bool selected = (idx == viewed);
				if(selected) {
					fill_rect(targ, hit, TAB_ACTIVE);
					rectangle bar = {hit.top + 2, hit.left, hit.bottom - 2, hit.left + 2};
					fill_rect(targ, bar, ACCENT);
				}
				if(give_mode && idx != give_source_pc && univ.party[idx].is_alive())
					frame_rect(targ, hit, ACCENT);
				rectangle icon = {hit.top + 2, hit.left, hit.top + 22, hit.left + 15};
				draw_pc_icon(targ, icon, univ.party[idx].which_graphic);
			}

			// Item rows: icon then name (and charges), scrolled independently.
			if(total == 0) {
				TextStyle empty_style = style;
				empty_style.colour = TEXT_DIM;
				win_draw_string(targ, g.list, "(empty)", eTextMode::ELLIPSIS, empty_style);
			}
			for(int r = 0; r < g.visible_rows; r++) {
				int pos = item_scroll + r;
				if(pos >= total) break;
				int slot = slots[pos];
				const cItem& item = pc.items[slot];
				rectangle item_row = {g.list.top + r * ITEM_ROW_H, g.list.left,
					g.list.top + (r + 1) * ITEM_ROW_H, g.list.right};
				bool selected = (slot == selected_item);
				if(selected) {
					// Text draws one line above its rect; lift the highlight so it
					// sits on the glyphs and item icon rather than below them.
					rectangle sel = {item_row.top - 10, item_row.left,
						item_row.top + 14, item_row.right};
					fill_rect(targ, sel, TAB_ACTIVE);
				}

				rectangle icon_r = {item_row.top - 4, item_row.left + 2,
					item_row.top - 4 + ITEM_ICON_SIZE, item_row.left + 2 + ITEM_ICON_SIZE};
				draw_item_icon(targ, icon_r, item.graphic_num);

				TextStyle item_style = style;
				item_style.pointSize = 12;
				item_style.lineHeight = 18;
				if(pc.equip[slot]) item_style.colour = ACCENT;
				std::string label = item.ident ? item.full_name : item.name;
				if(item.max_charges > 1 || item.charges > 1)
					label += " (" + std::to_string(int(item.charges)) + ")";
				rectangle name_r = item_row;
				name_r.left = icon_r.right + 6;
				name_r.right = g.list.right - 4;
				win_draw_string(targ, name_r, label, eTextMode::ELLIPSIS, item_style);
			}

			// Scrollbar (only when there is something to scroll).
			if(total > g.visible_rows) {
				fill_rect(targ, g.scrollbar, CONTENT_BG);
				rectangle thumb = scrollbar_thumb(g, total, item_scroll);
				fill_rect(targ, thumb, PANEL_BORDER);
			}

			// Anchored action bar for the selected item.
			fill_rect(targ, g.action_bar, PANEL_BG);
			rectangle bar_line2 = {g.action_bar.top, g.action_bar.left,
				g.action_bar.top + 1, g.action_bar.right};
			fill_rect(targ, bar_line2, PANEL_BORDER);
			TextStyle action_style = style;
			action_style.font = FONT_BOLD;
			action_style.pointSize = 11;
			action_style.lineHeight = 13;
			if(give_mode) {
				std::string prompt = "Give to which character?  Esc cancels";
				if(give_source_slot >= 0 && give_source_slot < int(pc.items.size())
					&& pc.items[give_source_slot].variety != eItemType::NO_ITEM)
					prompt = "Give " + (pc.items[give_source_slot].ident ? pc.items[give_source_slot].full_name : pc.items[give_source_slot].name)
						+ " to which character?  Esc cancels";
				win_draw_string(targ, {g.action_bar.top + 6 + TEXT_TOP_PAD, g.action_bar.left + 8,
					g.action_bar.top + 6 + TEXT_TOP_PAD + 14, g.action_bar.right - 8},
					prompt, eTextMode::ELLIPSIS, action_style);
			} else {
				for(int i = 0; i < ACTION_BUTTON_COUNT; i++) {
					rectangle br = action_button_rect(g, i);
					bool enabled = selected_item >= 0
						&& item_action_enabled(ACTION_BUTTONS[i], pc.items[selected_item], pc.is_alive());
					fill_rect(targ, br, enabled ? TAB_IDLE : CONTENT_BG);
					frame_rect(targ, br, enabled ? PANEL_BORDER : ui::Color{50, 54, 64, 255});
					TextStyle btn_style = action_style;
					btn_style.colour = enabled ? TEXT_MAIN : TEXT_DIM;
					const char* btn_label = selected_item >= 0
						? item_action_label(ACTION_BUTTONS[i], pc.items[selected_item])
						: item_action_name(ACTION_BUTTONS[i]);
					rectangle label = br;
					label.offset(0, 5);
					win_draw_string(targ, label, btn_label, eTextMode::CENTRE, btn_style);
				}
			}

			// Right-click action menu, over the rows/action bar.
			if(context_open && selected_item >= 0) {
				rectangle menu = context_menu_rect(context_at, content);
				fill_rect(targ, menu, PANEL_BG);
				frame_rect(targ, menu, ACCENT);
				for(int i = 0; i < ACTION_BUTTON_COUNT; i++) {
					rectangle mr = {menu.top + 4 + i * CONTEXT_ROW_H, menu.left + 4,
						menu.top + 4 + (i + 1) * CONTEXT_ROW_H, menu.right - 4};
					bool enabled = item_action_enabled(ACTION_BUTTONS[i], pc.items[selected_item], pc.is_alive());
					if(enabled) fill_rect(targ, mr, TAB_IDLE);
					TextStyle menu_style = action_style;
					menu_style.colour = enabled ? TEXT_MAIN : TEXT_DIM;
					win_draw_string(targ, {mr.top + 2, mr.left + 8, mr.bottom, mr.right},
						item_action_label(ACTION_BUTTONS[i], pc.items[selected_item]),
						eTextMode::ELLIPSIS, menu_style);
				}
			}
		}
	} else { // TAB_MAP
		MapGeometry g = map_geometry(content);
		if(minimap_renderer) {
			minimap_renderer(targ, g.map);
		} else {
			TextStyle map_style = style;
			map_style.font = FONT_BOLD;
			map_style.colour = TEXT_DIM;
			win_draw_string(targ, g.map, "MINIMAP", eTextMode::CENTRE, map_style);
		}
		// Journal and quest log are utility views, so they live on the MAP
		// tab alongside the minimap instead of hiding in the old menus.
		static const int MAP_ACTION_COUNT = 2;
		static const char* MAP_LABELS[] = {"Journal", "Quests"};
		fill_rect(targ, g.action_bar, PANEL_BG);
		fill_rect(targ, {g.action_bar.top, g.action_bar.left,
			g.action_bar.top + 1, g.action_bar.right}, PANEL_BORDER);
		TextStyle map_action_style = style;
		map_action_style.font = FONT_BOLD;
		map_action_style.pointSize = 11;
		map_action_style.lineHeight = 13;
		for(int i = 0; i < MAP_ACTION_COUNT; i++) {
			rectangle br = action_button_rect_in(g.action_bar, i, MAP_ACTION_COUNT);
			fill_rect(targ, br, TAB_IDLE);
			frame_rect(targ, br, PANEL_BORDER);
			TextStyle btn_style = map_action_style;
			btn_style.colour = TEXT_MAIN;
			rectangle label = br;
			label.offset(0, 5);
			win_draw_string(targ, label, MAP_LABELS[i], eTextMode::CENTRE, btn_style);
		}
	}
	
	// --- Log panel ---
	fill_rect(targ, logr, PANEL_BG);
	frame_rect(targ, logr, PANEL_BORDER);
	// Header
	rectangle log_head = {logr.top, logr.left, logr.top + 24, logr.right};
	fill_rect(targ, log_head, TAB_IDLE);
	TextStyle head_style;
	head_style.font = FONT_BOLD;
	head_style.colour = TEXT_DIM;
	head_style.pointSize = 10;
	head_style.lineHeight = 12;
	win_draw_string(targ, {log_head.top + 3 + TEXT_TOP_PAD, logr.left + 6,
		log_head.top + 3 + TEXT_TOP_PAD + 14, logr.right},
		"LOG", eTextMode::LEFT_TOP, head_style);
	
	// Log lines: newest at the bottom, show as many as fit.
	TextStyle log_style;
	log_style.font = FONT_PLAIN;
	log_style.colour = TEXT_MAIN;
	log_style.pointSize = 11;
	log_style.lineHeight = 18;
	int line_h = log_style.lineHeight;
	int avail = (logr.bottom - 4) - (log_head.bottom + 8 + TEXT_TOP_PAD);
	int max_lines = std::max(0, avail / line_h);
	size_t show = std::min(log_lines.size(), static_cast<size_t>(max_lines));
	rectangle line_rect = {log_head.bottom + 8 + TEXT_TOP_PAD, logr.left + 6, log_head.bottom + 8 + TEXT_TOP_PAD + line_h, logr.right - 6};
	auto it = log_lines.end() - show;
	for(size_t i = 0; i < show; i++, ++it) {
		log_style.colour = it->colour;
		win_draw_string(targ, line_rect, it->message, eTextMode::ELLIPSIS, log_style);
		line_rect.top += line_h;
		line_rect.bottom += line_h;
	}

	// --- Bottom action tray ---
	if(tray_visible(game_mode)) {
		rectangle tray = tray_rect();
		TrayLayout tl = tray_layout(tray, game_mode);
		if(!tl.items.empty()) {
			fill_rect(targ, tray, PANEL_BG);
			rectangle hairline = {tray.top, tray.left, tray.top + 1, tray.right};
			fill_rect(targ, hairline, PANEL_BORDER);
			for(int x : tl.separators)
				fill_rect(targ, {tray.top + 18, x, tray.bottom - 18, x + 1}, PANEL_BORDER);

			location mouse = display().mouse_position();
			TextStyle tray_style;
			tray_style.font = FONT_BOLD;
			tray_style.pointSize = 9;
			tray_style.lineHeight = 11;
			for(const TrayItem& item : tl.items) {
				bool hovered = mouse.in(item.rect);
				if(hovered)
					fill_roundrect(targ, item.rect, 6, ui::Color{38, 42, 52, 255});
				TextStyle label_style = tray_style;
				label_style.colour = hovered ? TEXT_MAIN : ui::Color{178, 184, 196, 255};
				if(toolbar_has_icon(item.btn)) {
					int cx = (item.rect.left + item.rect.right) / 2;
					rectangle icon_r = {item.rect.top + 8, cx - 16, item.rect.top + 40, cx + 16};
					draw_toolbar_icon(targ, icon_r, item.btn);
					rectangle label = {item.rect.top + 44, item.rect.left + 2,
						item.rect.bottom - 4, item.rect.right - 2};
					win_draw_string(targ, label, tray_label(item.btn), eTextMode::CENTRE, label_style);
				} else {
					// Text-only action: no icon, so the label keeps the same
					// rect (and therefore baseline) as the icon-branch labels.
					label_style.pointSize = 11;
					label_style.lineHeight = 13;
					rectangle label = {item.rect.top + 44, item.rect.left + 2,
						item.rect.bottom - 4, item.rect.right - 2};
					win_draw_string(targ, label, tray_label(item.btn), eTextMode::CENTRE, label_style);
				}
			}
		}
	}
}

bool cHudManager::handle_press(location p, bool right_button) {
	if(hud_hidden_while_targeting(game_mode))
		return false;
	rectangle panel = panel_rect();
	rectangle logr = log_rect();
	
	// Double-press on a panel snaps THAT panel home.
	static ui::Time last_press = {};
	static location last_press_pos;
	ui::Time now = press_clock().getElapsedTime();
	bool double_press = now.asMicroseconds() - last_press.asMicroseconds() < 400000
		&& std::abs(p.x - last_press_pos.x) < 12 && std::abs(p.y - last_press_pos.y) < 12;
	last_press = now;
	last_press_pos = p;
	
	if(p.in(logr)) {
		if(double_press) {
			log_offset = {0, 0};
			dragging = DRAG_NONE;
			return true;
		}
		dragging = DRAG_LOG;
		drag_grab = {p.x - logr.left, p.y - logr.top};
		return true;
	}
	// Bottom action tray (outside the tabbed panel).
	if(tray_visible(game_mode)) {
		rectangle tray = tray_rect();
		if(p.in(tray)) {
			TrayLayout tl = tray_layout(tray, game_mode);
			for(const TrayItem& item : tl.items) {
				if(p.in(item.rect)) {
					queue_action(HUD_TOOLBAR_BASE + static_cast<int>(item.btn), -1, -1, -1);
					dragging = DRAG_NONE;
					return true;
				}
			}
			if(double_press) {
				tray_offset = {0, 0};
				dragging = DRAG_NONE;
			} else {
				dragging = DRAG_TRAY;
				drag_grab = {p.x - tray.left, p.y - tray.top};
			}
			return true;
		}
	}

	if(!p.in(panel))
		return false;

	rectangle content = content_rect();

	// The right-click action menu is modal within the panel: click an action
	// to execute it, or click anywhere else to dismiss it.
	if(context_open) {
		rectangle menu = context_menu_rect(context_at, content);
		int viewed = viewed_items_pc();
		if(p.in(menu) && viewed >= 0 && selected_item >= 0) {
			int row = (p.y - (menu.top + 4)) / CONTEXT_ROW_H;
			if(row >= 0 && row < ACTION_BUTTON_COUNT) {
				int action = ACTION_BUTTONS[row];
				const cItem& item = univ.party[viewed].items[selected_item];
				if(item_action_enabled(action, item, univ.party[viewed].is_alive()))
					queue_action(action, viewed, selected_item);
			}
		}
		context_open = false;
		return true;
	}

	// Character icons in the Items tab select whose inventory is shown, or
	// act as give targets while the Give action is armed.
	int char_hit = character_icon_at(p);
	if(char_hit >= 0) {
		if(give_mode) {
			if(char_hit != give_source_pc && give_source_pc >= 0 && give_source_slot >= 0)
				queue_action(HUD_ITEM_GIVE, give_source_pc, give_source_slot, char_hit);
			give_mode = false;
			give_source_pc = give_source_slot = -1;
			dragging = DRAG_NONE;
			return true;
		}
		if(!right_button) {
			items_pc = char_hit;
			selected_item = -1;
			item_scroll = 0;
			shown_items_pc = char_hit;
		}
		dragging = DRAG_NONE;
		return true;
	}

	// MAP-tab utility buttons.
	if(active_tab == TAB_MAP) {
		MapGeometry g = map_geometry(content);
		if(p.in(g.action_bar)) {
			static const int MAP_ACTION_COUNT = 2;
			for(int i = 0; i < MAP_ACTION_COUNT; i++) {
				if(!p.in(action_button_rect_in(g.action_bar, i, MAP_ACTION_COUNT)))
					continue;
				queue_action(i == 0 ? HUD_JOURNAL : HUD_QUEST_LOG, -1, -1);
				dragging = DRAG_NONE;
				return true;
			}
			return true;
		}
	}

	// Party-tab interactions: select a row, or use the bottom action bar.
	if(active_tab == TAB_PARTY) {
		rectangle party_bar = bottom_action_bar(content);
		if(p.in(party_bar)) {
			std::vector<int> party_order = present_party_indices();
			int selected_index = -1;
			for(size_t i = 0; i < party_order.size(); i++)
				if(party_order[i] == selected_party_pc)
					selected_index = static_cast<int>(i);
			for(int i = 0; i < 4; i++) {
				if(!p.in(action_button_rect_in(party_bar, i, 4)))
					continue;
				switch(i) {
					case 0:
						if(selected_index > 0) {
							int target = party_order[selected_index - 1];
							queue_action(HUD_PARTY_MOVE_UP, selected_party_pc, -1, target);
							selected_party_pc = target;
							dragging = DRAG_NONE;
						}
						break;
					case 1:
						if(selected_index >= 0 && selected_index + 1 < int(party_order.size())) {
							int target = party_order[selected_index + 1];
							queue_action(HUD_PARTY_MOVE_DOWN, selected_party_pc, -1, target);
							selected_party_pc = target;
							dragging = DRAG_NONE;
						}
						break;
					case 2:
						if(selected_party_pc >= 0)
							queue_action(HUD_PARTY_INFO, selected_party_pc, -1);
						break;
					case 3:
						if(selected_party_pc >= 0)
							queue_action(HUD_PARTY_TRAIN, selected_party_pc, -1);
						break;
				}
				return true;
			}
			return true;
		}
		int row = 0;
		for(int idx : present_party_indices()) {
			if(p.in(pc_row_hit_rect(content, row))) {
				selected_party_pc = idx;
				static ui::Time last_party_press = {};
				static location last_party_pos;
				static int last_party_pc = -1;
				bool party_double = !right_button
					&& now.asMicroseconds() - last_party_press.asMicroseconds() < 400000
					&& last_party_pc == idx
					&& std::abs(p.x - last_party_pos.x) < 12
					&& std::abs(p.y - last_party_pos.y) < 12;
				last_party_press = now;
				last_party_pos = p;
				last_party_pc = idx;
				if(party_double)
					queue_action(HUD_PARTY_INFO, idx, -1);
				return true;
			}
			row++;
		}
	}

	// Items-tab interactions: scrollbar, action bar, and item rows.
	if(active_tab == TAB_ITEMS) {
		int viewed = viewed_items_pc();
		if(viewed >= 0) {
			const cPlayer& pc = univ.party[viewed];
			ItemsGeometry g = items_geometry(content);
			std::vector<int> slots = occupied_items(pc);
			int total = static_cast<int>(slots.size());

			if(p.in(g.scrollbar) && total > g.visible_rows) {
				dragging = DRAG_ITEM_SCROLL;
				item_scroll = scroll_from_pointer(g, p.y, total);
				return true;
			}

			if(p.in(g.action_bar)) {
				if(give_mode) {
					give_mode = false;
					give_source_pc = give_source_slot = -1;
					return true;
				}
				for(int i = 0; i < ACTION_BUTTON_COUNT; i++) {
					if(!p.in(action_button_rect(g, i)))
						continue;
					if(selected_item >= 0) {
						int action = ACTION_BUTTONS[i];
						const cItem& item = pc.items[selected_item];
						if(item_action_enabled(action, item, pc.is_alive())) {
							if(action == HUD_ITEM_GIVE) {
								give_mode = true;
								give_source_pc = viewed;
								give_source_slot = selected_item;
							} else {
								queue_action(action, viewed, selected_item);
							}
						}
					}
					return true;
				}
				return true;
			}

			if(p.in(g.list) && p.y < g.list.bottom) {
				int row = (p.y - g.list.top) / ITEM_ROW_H;
				int pos = item_scroll + row;
				if(pos >= 0 && pos < total) {
					int slot = slots[pos];
					selected_item = slot;
					give_mode = false;
					if(right_button) {
						context_open = true;
						context_at = p;
						return true;
					}
					// Double-click: use consumables, otherwise equip/unequip.
					static ui::Time last_item_press = {};
					static location last_item_pos;
					static int last_item_slot = -1, last_item_pc = -1;
					bool item_double = now.asMicroseconds() - last_item_press.asMicroseconds() < 400000
						&& last_item_pc == viewed && last_item_slot == slot
						&& std::abs(p.x - last_item_pos.x) < 12
						&& std::abs(p.y - last_item_pos.y) < 12;
					last_item_press = now;
					last_item_pos = p;
					last_item_slot = slot;
					last_item_pc = viewed;
					if(item_double) {
						const cItem& item = pc.items[slot];
						int action = item.can_use() ? HUD_ITEM_USE : HUD_ITEM_EQUIP;
						if(item_action_enabled(action, item, pc.is_alive()))
							queue_action(action, viewed, slot);
					}
					return true;
				}
			}

			// Clicking the title/character rail/list blank area cancels give mode.
			if(give_mode) {
				give_mode = false;
				give_source_pc = give_source_slot = -1;
				return true;
			}
		}
	}

	if(double_press) {
		panel_offset = {0, 0};
		dragging = DRAG_NONE;
		return true;
	}
	
	// Tab strip: switching tabs is immediate on press.
	rectangle strip = tab_strip_rect();
	if(p.in(strip)) {
		int w = strip.width() / HUD_TAB_COUNT;
		int tab = (p.x - strip.left) / w;
		if(tab >= 0 && tab < HUD_TAB_COUNT) {
			active_tab = tab;
			if(tab != TAB_ITEMS) {
				give_mode = false;
				context_open = false;
			}
		}
	}
	
	dragging = DRAG_PANEL;
	drag_grab = {p.x - panel.left, p.y - panel.top};
	return true;
}

bool cHudManager::handle_move(location p) {
	if(dragging == DRAG_NONE)
		return false;
	if(dragging == DRAG_ITEM_SCROLL) {
		int viewed = viewed_items_pc();
		if(viewed >= 0) {
			ItemsGeometry g = items_geometry(content_rect());
			int total = static_cast<int>(occupied_items(univ.party[viewed]).size());
			item_scroll = scroll_from_pointer(g, p.y, total);
		}
		return true;
	}
	cHudLayout lay = cHudLayout::compute(display().size().x, display().size().y);
	if(dragging == DRAG_TRAY) {
		location def_tl = lay.tray.topLeft();
		tray_offset = clamped_offset({p.x - drag_grab.x - def_tl.x, p.y - drag_grab.y - def_tl.y},
			lay.tray);
		return true;
	}
	if(dragging == DRAG_PANEL) {
		location def_tl = lay.tab_panel.topLeft();
		panel_offset = clamped_offset({p.x - drag_grab.x - def_tl.x, p.y - drag_grab.y - def_tl.y},
			lay.tab_panel);
	} else {
		location def_tl = lay.log.topLeft();
		log_offset = clamped_offset({p.x - drag_grab.x - def_tl.x, p.y - drag_grab.y - def_tl.y},
			lay.log);
	}
	return true;
}

bool cHudManager::handle_release(location /*p*/) {
	if(dragging == DRAG_NONE)
		return false;
	dragging = DRAG_NONE;
	return true;
}

void cHudManager::add_log(std::string msg) {
	add_log(std::move(msg), TEXT_MAIN);
}

void cHudManager::add_log(std::string msg, ui::Color colour) {
	// Collapse runs of identical messages is a phase-2 nicety; keep the raw
	// text for now, trimmed to one line.
	while(!msg.empty() && (msg.back() == '\n' || msg.back() == '\r'))
		msg.pop_back();
	if(msg.empty())
		return;
	log_lines.push_back({std::move(msg), colour});
	while(log_lines.size() > 200)
		log_lines.pop_front();
}
