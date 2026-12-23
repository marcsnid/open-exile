//
//  modern.hpp
//  BoE
//
//  The modern dialog engine: a from-scratch replacement for the legacy
//  DialogXML widget rendering, built for the HUD-remake interface:
//
//   - Dialogs are composited layers in the main window, always above the
//     HUD panels (the panels may sit anywhere, so the dialog centres itself
//     in the largest rectangle not covered by them).
//   - The confirm button is green and pinned bottom-right; cancel is red and
//     pinned bottom-left; neutral actions sit next to cancel.
//   - No horizontal paging and no horizontal scrolling anywhere: long content
//     becomes one vertically scrolling region.
//   - List specs get an optional pinned favourites strip at the top (the
//     spell picker uses this), with per-row star toggles.
//   - Every window is closable: close X in the title bar and Escape both
//     trigger the escape button.
//
//  Content is data driven. A cSpec can be built in code or converted from
//  any loaded XML dialog definition (spec_from_dialog), so the game's
//  existing dialog XML files feed the same modern chrome.
//
//  Replay compatibility: clicks are recorded and replayed as click_control
//  actions keyed by control id, exactly like the old framework. List specs
//  can translate legacy ids through on_alias so replays recorded against the
//  old dialogs keep working.
//

#ifndef BOE_DLOG_MODERN_HPP
#define BOE_DLOG_MODERN_HPP

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "dialogxml/dialogs/dialog_host.hpp"
#include "dialogxml/keycodes.hpp"
#include "location.hpp"

class cDialog;
class cFramerateLimiter;
namespace xml { class Element; }

namespace moddlg {

/// The role of a button decides its colour and footer position.
enum eBtnRole {
	BTN_OK,      ///< green, pinned bottom-right (also Next/Continue/Cast)
	BTN_CANCEL,  ///< red, pinned bottom-left
	BTN_NEUTRAL, ///< subdued, left group beside cancel (Record, Help, Copy...)
};

struct cBtn {
	std::string id;      ///< stable id; this is the id recorded/replayed
	std::string label;
	eBtnRole role = BTN_NEUTRAL;
	cKey key = {true, key_none, mod_none}; ///< optional hotkey
};

struct cEntry {
	std::string id;      ///< stable id; also the replay alias for this row
	std::string label;
	std::string detail;  ///< small second line, if any
	std::string tag;     ///< right-aligned text (spell cost, etc.)
	std::string level;   ///< small left tag ("L1"..."L7"); optional
	int pic = -1;        ///< optional icon (item graphic, etc.)
	short pic_type = 0;  ///< ePicType for the icon
	bool enabled = true;
	bool favorite = false;
	/// Draw the row with the positive/highlight accent (green) without
	/// changing its height. Used for "best skill" in the character picker.
	bool highlight = false;
};

struct cChip {
	std::string id;      ///< stable id; also the replay alias for this chip
	std::string label;
	std::string value;   ///< small right text (HP/SP, status)
	int pic = -1;        ///< PC portrait number; >= 0 draws the icon instead of the label
	bool enabled = true;
	bool active = false; ///< drawn as the current choice
	bool danger = false; ///< value drawn red (dead, low health...)
};

/// One labelled row of chips. height 0 means the default chip height; rows
/// with portraits set their own.
struct cChipRow {
	std::string label;
	std::vector<cChip> chips;
	int height = 0;
};

/// A read-only label/value row for info dialogs (spell info, item info, ...).
struct cStat {
	std::string label;
	std::string value;
};

/// A checkbox/toggle. Info dialogs use read-only toggles; preferences use
/// interactive ones via on_toggle.
struct cToggle {
	std::string id;
	std::string label;
	bool value = false;
	bool enabled = true;
};

/// A single-line text input. `numeric` accepts digits only; `auto_focus`
/// asks the engine to focus the field when the dialog first opens.
struct cInput {
	std::string id;
	std::string label;
	std::string value;
	bool numeric = false;
	size_t max_length = 240;
	bool auto_focus = false;
	bool multiline = false;
};

/// Small picture descriptor; type values match ePicType.
struct cPic {
	short num = 0;
	short type = 0;
	bool valid = false;
};

/// The data model of a modern dialog. The engine reads this live, so the
/// game can mutate it from the callbacks while the dialog is open.
class cSpec {
public:
	std::string id;      ///< dialog id, used for replay errors
	std::string title;
	std::vector<std::string> paragraphs;
	cPic pic;
	/// An optional large picture drawn across the body. Used by the map and
	/// full-page illustration dialogs. PIC_CUSTOM_FULL is supported.
	cPic full_pic;
	
	// List mode: entries are picked (single selection) and confirmed with the
	// default button. Message mode (list == false) shows paragraphs only.
	bool list = false;
	bool favourites = false;
	/// Ignore a window-close event while this dialog is open. The quit
	/// confirmation is opened by that very event, so it must not consume it
	/// again and immediately close itself.
	bool ignore_close = false;
	/// Set by custom on_draw content to close the dialog after the current
	/// frame. Used by the in-game talk/shop modals.
	bool close_now = false;
	/// Run after the ImGui frame has been presented. Callbacks that may open
	/// another modal (shop, sell, training, info) must use this instead of
	/// opening it inside on_draw.
	std::function<void()> post_frame;
	/// Allow a replay to end while this dialog is still open. The dialog is
	/// closed instead of throwing a desync error.
	bool allow_replay_end = false;
	/// Last chance to consume a replay action that is not a click_control or
	/// text-field action. Return true when consumed.
	std::function<bool(cSpec&, const std::string&, xml::Element&)> on_replay_action;
	/// Size and centre against the whole window instead of the HUD-free area.
	/// Used by the full-screen minimap dialog.
	bool fullscreen = false;
	/// Grow the dialog to at least half the window in each direction. Used by
	/// the journal, which is a browsing surface rather than a small prompt.
	bool large = false;
	/// A single-select list can close immediately when a row is activated.
	/// The callback sets selected_id; the engine returns it as the result.
	bool select_closes = false;
	std::string selected_id;
	std::vector<cEntry> entries;
	int sel = -1;        ///< selected entry index, in/out
	std::vector<cChipRow> chip_rows;
	std::vector<cStat> stats;      ///< label/value grid, drawn before content
	std::vector<cToggle> toggles;  ///< checkboxes, drawn before content
	std::vector<cInput> inputs;    ///< text fields, drawn before content
	/// Focus the first auto_focus input on the next frame.
	bool request_input_focus = false;
	std::string feedback;
	
	std::vector<cBtn> buttons;
	std::string default_btn; ///< Enter, double-activate; also the green button
	std::string escape_btn;  ///< Esc, close X
	
	// Hooks. All are optional.
	/// Called for every button activation. Return true to consume it and keep
	/// the dialog open (auxiliary buttons like Record); false to close with
	/// the button's id as the result.
	std::function<bool(cSpec&, const std::string&, long)> on_button;
	std::function<void(cSpec&)> on_select;    ///< list selection changed
	/// Row opened for info (right-click, alt-click, or the Info key).
	std::function<void(cSpec&, int, bool alt)> on_entry_menu;
	std::function<void(cSpec&)> on_favourite; ///< star toggled on an entry
	std::function<void(cSpec&, const std::string&)> on_chip; ///< chip clicked
	std::function<void(cSpec&, const std::string&, bool)> on_toggle; ///< checkbox changed
	/// A text field changed. The id and new value are supplied.
	std::function<void(cSpec&, const std::string&, const std::string&)> on_input;
	/// Draw custom ImGui content at the top of the scrolling body (e.g. a
	/// filename field for the save picker). Called before list entries.
	std::function<void(cSpec&)> on_draw;
	/// Replay/legacy alias translation. Return true if the id was consumed.
	/// Called when no button matches a click_control id.
	std::function<bool(cSpec&, const std::string&, long)> on_alias;
};

class cModernDialog {
	std::unique_ptr<cDialogHost> host;
	cSpec& spec;
	bool running = false;
	std::string result;
	cModernDialog* parent = nullptr;

	// Placement, in window logical units. ImGui owns the live geometry after
	// the first frame; this is only the initial position/size.
	rectangle initial_rect;
	std::string window_id;
	bool scroll_to_sel = false;
	bool close_requested = false;
	std::string focused_input;
	std::vector<std::function<void()>> deferred;

	// One iteration of the event/replay/render cycle. False when closed.
	bool step(cFramerateLimiter& fps_limiter);
	void handle_event(const ui::Event& event);
	// Dispatch a click_control id: buttons first, then the spec's alias hook.
	// Returns false when nothing matched (a replay desync).
	bool activate_by_id(const std::string& id, long mods);
	void do_button(size_t idx, long mods);
	void click_entry(int idx, long mods, bool menu = false);
	void click_chip(int row, int idx, long mods);
	void click_fav_chip(int idx, long mods);
	void toggle_favorite(int idx);
	/// The index in spec.entries of the idx-th favourited entry.
	int fav_entry_index(int fav_idx) const;
	void ensure_visible(int idx);
	// Queue an action to run after the ImGui frame is presented, so a callback
	// may safely open another dialog.
	void queue(std::function<void()> fn);
	void flush_deferred();
	void trigger_escape(long mods);
	void trigger_default(long mods);
	void draw();
	void draw_title_bar();
	void draw_chip_rows();
	void draw_favourites();
	void draw_content();
	void draw_footer();
	void handle_imkeys();
	void record_input_diff(const std::string& before, const std::string& after);
	bool chip_button(int row, int idx, float row_h);
	// Texture top-left in window px for a dialog of logical size w x h.
	rectangle place_in_free_space(int w, int h, double sc) const;

public:
	/// Prepares the dialog; layout happens when run() opens it.
	explicit cModernDialog(cSpec& spec, cModernDialog* parent = nullptr);
	~cModernDialog();
	/// Run modally; returns the id of the activated button.
	std::string run();
	cSpec& getSpec() { return spec; }
	
	/// Provides the rects (window px, logical units) that dialogs should
	/// avoid covering. The game installs one that reports the HUD panels.
	static void set_free_space_provider(std::function<std::vector<rectangle>()> fn);
	/// The largest axis-aligned rectangle of the area not covered by occupied
	/// rects; used for sizing and centring dialogs around the HUD.
	static rectangle largest_free_rect(const rectangle& area, const std::vector<rectangle>& occupied, int cell = 16);
	
	static const int SHADOW;
};

/// Role classification for buttons that don't carry a default/escape flag.
eBtnRole role_for_label(const std::string& label);

/// Convert a loaded (and customised) XML dialog into a modern spec. Texts,
/// buttons and the pict are read from the live controls, in reading order.
cSpec spec_from_dialog(cDialog& dlg, std::string id);
/// Whether the dialog can be faithfully rendered by the modern engine: every
/// interactive control must be a button. Dialogs with text fields, led
/// groups, stacks, scroll panes or tilemaps are not supported yet and must
/// keep using the legacy widget path.
bool dialog_supported(cDialog& dlg);

/// Draw a game picture using the modern dialog's picture routines. Intended
/// for custom on_draw content (talk portraits, shop faces, etc.).
void draw_pict_at(short num, short type, float x, float y, float w, float h);

/// True while any modern modal dialog is running. Used by the modern startup
/// menu so it doesn't build a nested ImGui frame underneath a modal repaint.
bool dialogs_open();

/// Build a spec, run it modally, return the pressed button id.
std::string show(cSpec& spec);

}

#endif
