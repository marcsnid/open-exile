//
//  hud_manager.hpp
//  BoE
//
//  The HUD remake (phase 1): a manager for the overlay HUD drawn over the
//  full-window map. Phase 1 delivers the skeleton:
//
//   - Top-right tabbed panel (Party / Items / Map), draggable anywhere on it;
//     the log panel beneath it moves with it as one column.
//   - The log records every message that goes through add_string_to_buf.
//
//  All rects are window logical units (the HiDPI model); the HUD is drawn in
//  native view over the full-bleed map.
//

#ifndef BOE_GAME_HUD_HUD_MANAGER
#define BOE_GAME_HUD_HUD_MANAGER

#include <deque>
#include <functional>
#include <string>

#include "location.hpp"

#include <ui/Graphics/Color.hpp>

namespace ui {
struct RenderTarget;
struct Clock;
}

namespace ui { struct RenderTarget; }

const int HUD_TAB_COUNT = 3;

// Actions the HUD can hand to the game layer. The HUD only queues these;
// boe.actions.cpp turns them into the real game rules.
enum eHudAction {
	HUD_ITEM_NONE = 0,
	HUD_ITEM_USE,
	HUD_ITEM_EQUIP,
	HUD_ITEM_GIVE,
	HUD_ITEM_DROP,
	HUD_ITEM_IDENTIFY,
	HUD_ITEM_INFO,
	// Party-tab actions (handled by the game layer).
	HUD_PARTY_MOVE_UP = 100,
	HUD_PARTY_MOVE_DOWN = 101,
	HUD_PARTY_INFO = 102,
	HUD_PARTY_TRAIN = 103,
	// MAP-tab utility buttons. Keep these below HUD_TOOLBAR_BASE so the
	// toolbar dispatch does not swallow them.
	HUD_JOURNAL = 90,
	HUD_QUEST_LOG = 91,
	// Bottom action tray: HUD_TOOLBAR_BASE + eToolbarButton.
	HUD_TOOLBAR_BASE = 200,
};

struct cHudManager {
	// Tab indices.
	enum { TAB_PARTY = 0, TAB_ITEMS = 1, TAB_MAP = 2 };
	
	static cHudManager& get();
	
	// Current rects (default slot + drag offset, clamped to the window).
	// Modern dialogs avoid these surfaces and draw above them.
	rectangle panel_rect() const;
	rectangle log_rect() const;
	rectangle stat_bar_rect() const;
	rectangle tab_strip_rect() const;
	rectangle tab_rect(int tab) const;
	rectangle tray_rect() const;
	
	// Draw the whole HUD onto the main window target. Must be called in
	// native view (window px).
	void draw(ui::RenderTarget& targ);

	// The MAP tab needs the game's minimap renderer. Installed by the game so
	// the HUD stays linkable in boe_test without the game action layer.
	void set_minimap_renderer(std::function<void(ui::RenderTarget&, rectangle)> fn) {
		minimap_renderer = std::move(fn);
	}
	int current_tab() const { return active_tab; }
	
	// Input, in window px. Press returns true when the HUD consumed the
	// click (it must not fall through to the map).
	bool handle_press(location win_px, bool right_button);
	bool handle_move(location win_px);
	bool handle_release(location win_px);
	// Mouse wheel over the Items tab. Returns true when the HUD used it.
	bool handle_scroll(int delta, location win_px);
	// Escape cancels the Items tab's give/context modes.
	bool handle_cancel();
	// True when the point is over any HUD surface rather than the map.
	bool over_hud(location win_px) const;
	// Persist/restore panel, log and tray offsets with the preferences.
	void save_positions();
	void load_positions();
	
	// Dequeue an action triggered by the last click. The game layer executes
	// it and advances time; the HUD itself does not call game code.
	bool take_pending_action(int& action, int& pc, int& slot, int& target);
	
	// Append a message to the log panel.
	void add_log(std::string msg);
	void add_log(std::string msg, ui::Color colour);

	// The game sets its current mode before drawing; the HUD uses it to pick
	// the action-tray button set without linking against game state.
	void set_game_mode(int mode) { game_mode = mode; }
	
	int active_tab = TAB_PARTY;
	std::function<void(ui::RenderTarget&, rectangle)> minimap_renderer;
	
private:
	cHudManager() = default;
	
	// The PC whose inventory the Items tab is showing. -1 follows the active
	// PC; clicking a character icon in the tab pins an explicit choice.
	int items_pc = -1;
	int viewed_items_pc() const;
	int character_icon_at(location win_px) const;
	rectangle content_rect() const;

	// Items-tab state: selected item slot, scroll offset, target-pick mode,
	// and the right-click action menu.
	int game_mode = 0;
	int selected_item = -1;
	int selected_party_pc = -1;
	int item_scroll = 0;
	int shown_items_pc = -1;
	bool give_mode = false;
	int give_source_pc = -1;
	int give_source_slot = -1;
	bool context_open = false;
	location context_at;
	void queue_action(int action, int pc, int slot, int target = -1);
	int pending_action = HUD_ITEM_NONE;
	int pending_pc = -1;
	int pending_slot = -1;
	int pending_target = -1;
	
	enum DragTarget { DRAG_NONE, DRAG_PANEL, DRAG_LOG, DRAG_TRAY, DRAG_ITEM_SCROLL };
	DragTarget dragging = DRAG_NONE;
	location drag_grab;   // grab point relative to the dragged panel's top-left
	location panel_offset; // current offset from the default panel slot
	location log_offset;   // current offset from the default log slot
	location tray_offset;  // current offset from the default tray slot
	ui::Clock& press_clock();  // double-press timing (snap home)
	
	struct LogLine {
		std::string message;
		ui::Color colour;
	};
	std::deque<LogLine> log_lines;
};

cHudManager& hud();

#endif
