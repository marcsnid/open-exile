
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cstdio>
#include <list>
#include <unordered_map>
#include <memory>

#include "client/display.hpp"
#include "gamedef/ruleset.hpp"
#include "boe.global.hpp"

#include "universe/universe.hpp"
#include "gamedef/game_def.hpp"
#include "boe.graphics.hpp"
#include "boe.main.hpp"
#include "boe.newgraph.hpp"
#include "boe.graphutil.hpp"
#include "boe.monster.hpp"
#include "boe.locutils.hpp"
#include "boe.text.hpp"
#include "gfx/render_image.hpp"
#include "gfx/backend/backend.hpp"
#include "gfx/backend/compat/compat_renderer.hpp"

namespace gfx = boe::gfx;
#include "gfx/render_shapes.hpp"
#include "gfx/render_text.hpp"
#include "gfx/tiling.hpp"
#include "sounds.hpp"
#include "mathutil.hpp"
#include "dialogxml/widgets/button.hpp"
#include "tools/enum_map.hpp"
#include "tools/drawable_manager.hpp"

#include "boe.party.hpp"
#include "boe.town.hpp"
#include "boe.items.hpp"
#include "boe.dlgutil.hpp"
#include "boe.infodlg.hpp"
#include "boe.ui.hpp"

#include "dialogxml/widgets/scrollbar.hpp"

#include "fileio/resmgr/res_image.hpp"
#include "boe.menus.hpp"
#include "tools/winutil.hpp"
#include "tools/prefs.hpp"
#include "replay.hpp"
#include "tools/stringutil.hpp"
#include "hud/mapview.hpp"
#include "hud/hud_manager.hpp"
#include <fmt/format.h>


#ifndef MSBUILD_GITREV
#include "tools/gitrev.hpp"
#endif

extern eItemWinMode stat_window;
extern eGameMode overall_mode;
extern short current_spell_range;
extern bool party_in_memory;
extern bool flushingInput;
extern bool cartoon_happening, fog_lifted;
extern short anim_step;
extern effect_pat_type current_pat;
extern location center;
extern short which_combat_type;
extern bool monsters_going,boom_anim_active;
extern ui::Image spell_pict;
extern short current_ground;
extern short num_targets_left;
extern location spell_targets[8];
extern std::shared_ptr<cScrollbar> text_sbar,item_sbar,shop_sbar;
extern std::shared_ptr<cButton> done_btn, help_btn;
extern const rectangle sbar_rect,item_sbar_rect,shop_sbar_rect;
extern rectangle talk_area_rect, word_place_rect;
extern location store_anim_ul;
extern long register_flag;
extern long ed_flag,ed_key;
extern short fast_bang;
extern tessel_ref_t bg[];
extern cUniverse univ;
extern cCustomGraphics spec_scen_g;
bool map_visible = false;
extern std::string save_talk_str1, save_talk_str2;
extern cDrawableManager drawable_mgr;
extern void close_map(bool record = false);

extern location mouse_window_coords();
extern bool mouse_to_terrain_coords(location& out_loc, bool relative);

rectangle		menuBarRect;
Region originalGrayRgn, newGrayRgn, underBarRgn;

extern enum_map(eGuiArea, rectangle) win_to_rects;


rectangle	top_left_rec = {0,0,36,28};
short which_graphic_index[6] = {50,50,50,50,50,50};

char combat_graphics[5] = {28,29,36,79,2};
short debug_nums[6] = {0,0,0,0,0,0};

char light_area[MAP_VIEW_MAX][MAP_VIEW_MAX];

// Declare the graphics
ui::RenderTexture& pc_stats_gworld() {
	static ui::RenderTexture instance;
	return instance;
}
ui::RenderTexture& item_stats_gworld() {
	static ui::RenderTexture instance;
	return instance;
}
ui::RenderTexture& text_area_gworld() {
	static ui::RenderTexture instance;
	return instance;
}
ui::RenderTexture& terrain_screen_gworld() {
	static ui::RenderTexture instance;
	return instance;
}
ui::RenderTexture& text_bar_gworld() {
	static ui::RenderTexture instance;
	return instance;
}
ui::RenderTexture& map_gworld() {
	static ui::RenderTexture instance;
	return instance;
}


bool has_run_anim = false,currently_loading_graphics = false;

rectangle main_win_rect = {0,0,410,250};
rectangle main_win2_source_rect = {0,0,410,265};
rectangle main_win2_rect = {0,250,410,515};

rectangle tiny_world_1_source_rect = {0,0,190,145},
tiny_world_1_rect = {195,242,385,475};

rectangle share_mess_source_rect = {0,0,59,120},
share_mess_rect = {120,384,179,504};
rectangle start_buttons_source_rect = {0,0,186,190},
start_buttons_rect = {214,30,400,220};

char anim_str[60];
location anim_str_loc;

extern tessel_ref_t bw_pats[6];

extern short combat_posing_monster , current_working_monster ; // 0-5 PC 100 + x - monster x
bool supressing_some_spaces = false;
location ok_space[4] = {loc(),loc(),loc(),loc()};
ui::Image hold_pict;

// The game window is never smaller than 1280x720. The UI is a fixed 605x430
// design space, so the only way to meet that floor is to magnify the canvas;
// the canvas then fills the window exactly. The UIScale preference is left
// untouched (the override is process-local), so the player's choice returns as
// soon as the display constraint no longer forces a larger scale.
//
// This is deliberately a stopgap: it keeps the game usable from a 1280x720
// Steam Deck up to a high-DPI monitor without redesigning the layout. A real
// responsive layout is what makes non-integer magnification unnecessary.
// The HUD remake: the window is no longer a fixed canvas magnified to fit,
// so the UI scale is just the preference (startup screens and dialogs use
// it; the map ignores it). The old floor logic is gone with the canvas.
static double effective_ui_scale(double requested, const ui::VideoMode& desktop, int y_offset) {
	(void) desktop;
	(void) y_offset;
	return requested;
}

static void loadImageToRenderTexture(ui::RenderTexture& tex, std::string imgName);

void refit_main_window() {
	// Everything that depends on the window size, re-derived after a resize:
	// the map view (tile count + blit crop), the map texture (recreated at the
	// new size), the design view (refit + recentred) and the UI scale
	// override the text pipeline uses.
	int w = display().size().x, h = display().size().y;
	bool size_changed = (w != map_view().window_w || h != map_view().window_h);
	refresh_map_view(w, h);
	if(size_changed)
		loadImageToRenderTexture(terrain_screen_gworld(), "terscreen");
	ui::FloatRect mainPort = compute_viewport(display().size(), 5, 0, 0, 0);
	display().set_design_view({boe_width, boe_height}, mainPort);
	update_ui_scale_override();
}

void update_ui_scale_override() {
	ui::Vector2u win = display().size();
	double fit = std::min(win.x / double(boe_width),
							  (win.y - os_specific_y_offset()) / double(boe_height));
	set_ui_scale_override(fit);
}

void adjust_window_mode() {
	ui::ContextSettings winSettings;
	winSettings.stencilBits = 1;
	ui::VideoMode desktop = ui::VideoMode::getDesktopMode();
	hideMenuBar();
	double requested_scale = get_float_pref("UIScale", fallback_scale());
	if(requested_scale < 0.1) requested_scale = 1.0;
	// From here on the whole process (text, art, dialogs, hit testing) uses the
	// effective scale, so the UI agrees with the window it is drawn into.
	int width = 0, height = 0;
	
	// TODO: Make display_mode an enum
	// 0 - center 1- ul 2 - ur 3 - dl 4 - dr 5 - small win
	// Default to the small window on a fresh install; falling back to 0 here
	// used to launch first-time players in a borderless fullscreen.
	int mode = get_int_pref("DisplayMode", 5);
	
	// The HUD remake: windowed mode is freely resizable (1280x720 minimum,
	// remembered size) and the map fills it at a fixed 2x zoom. Fullscreen
	// modes still create a borderless window of the desktop size.
	bool fullscreen = (mode != 5);
	if(fullscreen) hideMenuBar();
	if(fullscreen) {
		width = static_cast<int>(desktop.width);
		height = static_cast<int>(desktop.height);
	} else {
		width = get_int_pref("MainWindowW", 1280);
		height = get_int_pref("MainWindowH", 720);
		width = std::clamp(width, 1280, static_cast<int>(desktop.width));
		height = std::clamp(height, 720, static_cast<int>(desktop.height));
	}
	// The text pipeline multiplies design-unit positions by get_ui_scale();
	// with the responsive design view the true px-per-design-unit is the fit
	// scale, so the override follows the fit. This keeps startup/dialog text
	// and the HUD text on ONE scale. The UIScale pref is never rewritten.
	update_ui_scale_override();
	int winHeight = height + os_specific_y_offset();
	// Player decision: the window does NOT resize. It opens at the remembered
	// size (1280x720 default) and stays there.
	Uint32 style = fullscreen ? ui::Style::None : (ui::Style::Titlebar | ui::Style::Close);
	display().create(ui::VideoMode(width, winHeight, 32), current_game_def().title, style, winSettings);
	if(!fullscreen) {
		int win_x = get_int_pref("MainWindowX", static_cast<int>((desktop.width - width) / 2));
		int win_y = get_int_pref("MainWindowY", static_cast<int>((desktop.height - winHeight) / 2));
		// The remembered position may predate a larger minimum window size, so
		// keep the window on screen instead of restoring it partly off the edge.
		win_x = std::clamp(win_x, 0, std::max(0, static_cast<int>(desktop.width) - width));
		win_y = std::clamp(win_y, 0, std::max(0, static_cast<int>(desktop.height) - winHeight));
		display().set_position({win_x, win_y});
	} else if(mode == 0) {
		display().set_position({static_cast<int>((desktop.width - width) / 2), static_cast<int>((desktop.height - winHeight) / 2)});
	} else {
		// Corners: 1 = top left, 2 = top right, 3 = bottom left, 4 = bottom right
		int win_x = (mode == 2 || mode == 4) ? static_cast<int>(desktop.width) - width : 0;
		int win_y = (mode == 3 || mode == 4) ? static_cast<int>(desktop.height) - winHeight : 0;
		display().set_position({win_x, win_y});
	}

	// Initialize the view
	refresh_map_view(display().size().x, display().size().y);
	ui::FloatRect mainPort = compute_viewport(display().size(), mode, 0, width, height);
	// The view's coordinate rect is the BASE design canvas; the viewport
	// maps it onto the window (uniform fit, centred). Passing the window size
	// here broke the px-per-design-unit scale (and with it, startup clicks).
	display().set_design_view({boe_width, boe_height}, mainPort);
	
#ifndef __APPLE__ // This overrides Dock icon on OSX, which isn't what we want at all
	const ImageRsrc& icon = ResMgr::graphics.get("icon", true);
	display().set_icon(icon->getSize().x, icon->getSize().y, icon->copyToImage().getPixelsPtr());
#endif

#ifdef _WIN32
	// On windows, the file dialogs are constructed with mainPtr() as a parent,
	// so they need to be reconstructed after mainPtr() is.
	init_fileio();
#endif
	init_menubar();
	adjust_window_for_menubar(mode, width, height);
	showMenuBar();
}

// Viewport is applied to the View and designates where in the OS window the source of the View is drawn.
ui::FloatRect compute_viewport(ui::Vector2u window_size, int mode, float ui_scale, float width, float height) {

	ui::FloatRect viewport;

	// Dimensions of the OS window.
	rectangle windRect { 0, 0, static_cast<int>(window_size.y), static_cast<int>(window_size.x) };

	// The HUD remake: the design canvas (startup screens, dialogs) is fitted
	// uniformly into the window and centred, at any window size.
	float fit = std::min(window_size.x / float(boe_width),
						 (window_size.y - os_specific_y_offset()) / float(boe_height));
	viewport.width  = fit * boe_width / windRect.width();
	viewport.height = fit * boe_height / windRect.height();
	viewport.left = (windRect.width() - fit * boe_width) / 2 / windRect.width();
	viewport.top  = (windRect.height() - os_specific_y_offset() - fit * boe_height) / 2 / windRect.height()
				  + float(os_specific_y_offset()) / windRect.height();
	(void) ui_scale;
	(void) width;
	(void) height;
	(void) mode;
	return viewport;
}
void init_startup() {}

void draw_startup(short) {
	if(startup_menu_is_modern())
		draw_modern_startup();
}

bool arrow_button_click(rectangle button_rect, cFramerateLimiter* fps_limiter) {
	if(recording){
		// In a replay, this action is purely cosmetic, for playing the animation and sound
		// accompanying a click on a button whose real action is recorded afterward
		record_action("arrow_button_click", util::lexical_cast<std::string>(button_rect));
	}
	
	// Draw depressed:
	display().use_design_view();
	clip_rect(mainPtr(), button_rect);
	refresh_stat_areas(1);
	display().present();

	// Mini-event loop so that the click doesn't happen until releasing the mouse button:
	bool done = false, clicked = false, depressed = true;
	if(replaying) clicked = true;
	else{
		ui::Event e;
		while(!done){
			refresh_stat_areas(depressed ? 1 : 0);
			while(display().poll_event(e)){
				if(e.type == ui::Event::MouseButtonReleased){
					done = true;
					location clickPos = mouse_window_coords();
					clicked = button_rect.contains(clickPos);
					depressed = false;
					break;
				} else if(e.type == ui::Event::MouseMoved){
					location toPos = mouse_window_coords();
					depressed = button_rect.contains(toPos);
				}
			}
			fps_limiter->frame_finished();
		}
	}
	
	undo_clip(mainPtr());
	play_sound(37, time_in_ticks(5));
	refresh_stat_areas(0);
	return clicked;
}



void reload_startup() {
	close_map();
	init_startup();
	
	text_sbar->hide();
	item_sbar->hide();
	shop_sbar->hide();
	done_btn->hide();
	help_btn->hide();
}

void end_startup() {
	load_main_screen();
	
	text_sbar->show();
	item_sbar->show();
}

static void loadImageToRenderTexture(ui::RenderTexture& tex, std::string imgName) {
	// The HUD remake retires the terscreen frame art: the map texture is
	// created at the window-derived map size and cleared, then tiles are
	// drawn straight onto it.
	clear_scale_aware_text(tex);
	const map_view_t& mv = map_view();
	tex.create(mv.tex_w(), mv.tex_h());
	tex.clear(ui::Color::Black);
}

static void loadStatsImageToRenderTexture(ui::RenderTexture& tex, std::string imgName) {
	// Clear scale-aware text stored for the previous texture instance:
	clear_scale_aware_text(tex);

	ui::Texture& temp_gworld = *ResMgr::graphics.get(imgName);
	rectangle texrect(temp_gworld);
	if(std::getenv("BOE_DEBUG_BG")) {
		temp_gworld.copyToImage().saveToFile("/tmp/bgsrc-" + imgName + ".png");
		std::cerr << "loadImage " << imgName << " src=" << temp_gworld.getSize().x << "x" << temp_gworld.getSize().y
			<< " rect=" << texrect.width() << "x" << texrect.height() << std::endl;
	}
	tex.create(texrect.width(), texrect.height());
	tex.clear(ui::Color::Black);
	rect_draw_some_item(temp_gworld, texrect, tex, texrect, ui::BlendNone);
	if(std::getenv("BOE_DEBUG_BG")) {
		SDL_Surface* raw = SDL_RenderReadPixels(tex.getRenderer(), nullptr);
		if(raw) { IMG_SavePNG(raw, ("/tmp/bgtest-" + imgName + ".png").c_str()); SDL_DestroySurface(raw); }
		tex.clear(ui::Color::Blue);
		ui::Sprite direct(temp_gworld);
		direct.setTextureRect(ui::IntRect(0,0,texrect.width(),texrect.height()));
		tex.draw(direct, ui::BlendNone);
		raw = SDL_RenderReadPixels(tex.getRenderer(), nullptr);
		if(raw) { IMG_SavePNG(raw, ("/tmp/bgdirect-" + imgName + ".png").c_str()); SDL_DestroySurface(raw); }
		tex.display();
		tex.getTexture().copyToImage().saveToFile("/tmp/bg-" + imgName + ".png");
		ui::RenderTexture check;
		check.create(texrect.width(), texrect.height());
		gfx::CompatTextureView cv(temp_gworld);
		gfx::CompatRenderTarget ct(check);
		gfx::renderer().draw_texture(ct, cv, gfx::to_rect(texrect), gfx::to_rect(texrect), gfx::BlendMode::None, gfx::WHITE);
		check.display();
		check.getTexture().copyToImage().saveToFile("/tmp/bgcheck-" + imgName + ".png");
	}
}

void load_main_screen() {
	if(std::getenv("BOE_DEBUG_RENDER")) std::cerr << "load_main_screen begin" << std::endl;
	// Preload the main game interface images
	ResMgr::graphics.get("invenbtns");
	refresh_map_view(display().size().x, display().size().y);
	loadImageToRenderTexture(terrain_screen_gworld(), "terscreen");
	loadStatsImageToRenderTexture(pc_stats_gworld(), "statarea");
	loadStatsImageToRenderTexture(item_stats_gworld(), "inventory");
	loadStatsImageToRenderTexture(text_area_gworld(), "transcript");
	loadStatsImageToRenderTexture(text_bar_gworld(), "textbar");
	ResMgr::graphics.get("buttons");
	if(std::getenv("BOE_DEBUG_RENDER")) {
		auto sz=[](ui::RenderTexture& t){return std::to_string(t.getSize().x)+"x"+std::to_string(t.getSize().y);};
		std::cerr << "load_main_screen sizes: terrain=" << sz(terrain_screen_gworld())
			<< " stats=" << sz(pc_stats_gworld()) << " inven=" << sz(item_stats_gworld())
			<< " text=" << sz(text_area_gworld()) << " bar=" << sz(text_bar_gworld()) << std::endl;
	}
}

extern bool modern_talk_active;

void redraw_screen(int refresh) {
	// We may need to update some of the offscreen textures
	if(overall_mode != MODE_STARTUP) {
		if(refresh & REFRESH_TERRAIN) draw_terrain(1);
		if(refresh & REFRESH_STATS) put_pc_screen();
		if(refresh & REFRESH_INVEN) put_item_screen(stat_window);
		if(refresh & REFRESH_TRANS) print_buf();
	}

	// Temporarily switch to the original view to fill in the background
	display().use_native_view();
	put_background();
	display().use_design_view();
	switch(overall_mode) {
		case MODE_STARTUP:
			draw_startup(0);
			break;
		case MODE_TALKING:
			break;
		case MODE_SHOPPING:
			break;
		default:
			redraw_terrain();
			// The HUD remake: the old info strip and toolbar are retired;
			// phase 2 brings the new log and action tray.
			break;
	}
	if(overall_mode != MODE_STARTUP) {
		display().use_native_view();
		if(overall_mode == MODE_COMBAT)
			frame_active_pc(univ.current_pc().combat_pos);
		if(overall_mode == MODE_FANCY_TARGET)
			draw_targets(center);
		if(!is_out())
			draw_targeting_line();
		hud().set_game_mode(overall_mode);
	hud().draw(mainPtr());
		display().use_design_view();
	}
	drawable_mgr.draw_all();

	extern location get_cur_direction();
	get_cur_direction();
	if(std::getenv("BOE_DEBUG_BLACK")) {
		SDL_Renderer* r = display().native_window()->getRenderer();
		SDL_Surface* px = SDL_RenderReadPixels(r, nullptr);
		if(px) {
			const unsigned char* base = (const unsigned char*)px->pixels;
			auto sample = [&](int x, int y) {
				const unsigned char* row = base + y * px->pitch;
				return (row[x*4] << 16) | (row[x*4+1] << 8) | row[x*4+2];
			};
			std::fprintf(stderr, "MAINPIX win=%ux%u center=%06X tl=%06X\n",
				px->w, px->h, sample(px->w/2, px->h/2), sample(2,2));
			SDL_DestroySurface(px);
		}
	}
	display().present();
}

void put_background() {
	if(overall_mode == MODE_STARTUP && startup_menu_is_modern()) {
		draw_modern_startup_background();
		return;
	}
	tessel_ref_t bg_pict;
	
	if(overall_mode == MODE_STARTUP)
		bg_pict = bg[8];
	else if(overall_mode == MODE_RESTING)
		bg_pict = bg[4];
	else if(is_out()) {
		if(univ.out->bg_out >= 0)
			bg_pict = bg[univ.out->bg_out];
		else bg_pict = bg[univ.scenario.bg_out];
	} else if(is_combat()) {
		if(which_combat_type == 1 && univ.town->bg_fight >= 0) // TODO: Verify this means town combat
			bg_pict = bg[univ.town->bg_fight];
		else if(univ.out->bg_fight >= 0)
			bg_pict = bg[univ.out->bg_fight];
		else bg_pict = bg[univ.scenario.bg_fight];
	} else if(univ.town->lighting_type != LIGHT_NORMAL) {
		if(univ.town->bg_town >= 0)
			bg_pict = bg[univ.town->bg_town];
		else if(univ.out->bg_dungeon >= 0)
			bg_pict = bg[univ.out->bg_dungeon];
		else bg_pict = bg[univ.scenario.bg_dungeon];
	} else {
		if(univ.town->bg_town >= 0)
			bg_pict = bg[univ.town->bg_town];
		else if(univ.out->bg_town >= 0)
			bg_pict = bg[univ.out->bg_town];
		else bg_pict = bg[univ.scenario.bg_town];
	}
	tileImage(mainPtr(), rectangle(mainPtr()), bg_pict);
}

std::pair<std::string, std::string> text_bar_text() {
	std::string text = "";
	std::string right_text = "";

	text = get_location();

	if((is_combat()) && univ.party.valid_index(univ.cur_pc) && !monsters_going) {
		std::ostringstream sout;

		cPlayer& current_pc = univ.current_pc();
		sout << current_pc.name << " (ap: " << current_pc.ap << ')';

		// Spellcasters print a hint for recasting.
		// There's not enough space to print 2 hints for dual-casters,
		// so just handle the last type cast.
		eSkill type = current_pc.last_cast_type;
		std::string hint_prefix = "";
		std::ostringstream hint_out;
		switch(type){
			case eSkill::MAGE_SPELLS:
				hint_prefix = "M";
				break;
			case eSkill::PRIEST_SPELLS:
				hint_prefix = "P";
				break;
			// The only other expected value is eSkill::INVALID
			default:
				break;
		}
		if(!hint_prefix.empty()){
			hint_out << hint_prefix << ": ";
			if(current_pc.last_cast[type] != eSpell::NONE){
				const cSpell& spell = (*current_pc.last_cast[type]);
				if(pc_can_cast_spell(current_pc,type) == CAST_OK && spell.cost <= current_pc.get_magic()) {
					hint_out << "Recast " << spell.name();
				}else{
					hint_out << "Cannot recast";
				}
			}else{
				hint_out << "No spell to recast";
			}
		}

		text = sout.str();
		right_text = hint_out.str();
	}
	if((is_combat()) && (monsters_going))
		// Print bar for 1st monster with >0 ap - that is monster that is going
		for(short i = 0; i < univ.town.monst.size(); i++)
			if((univ.town.monst[i].is_alive()) && (univ.town.monst[i].ap > 0)) {
				text = print_monster_going(univ.town.monst[i].number,univ.town.monst[i].ap);
				i = 400;
			}

	return std::make_pair(text, right_text);
}

void draw_text_bar() {
	// The HUD remake: the old info strip is retired.
}

void draw_text_bar(std::pair<std::string,std::string> text) {
	// The HUD remake: the old info strip is retired.
	return;
	static std::pair<std::string,std::string> store_text = std::make_pair("", "");
	static bool had_statuses = false;
	bool has_statuses = false;
	for(auto next : univ.party.status) {
		if(next.second > 0) {
			has_statuses = true;
		}
	}
	if(text.first != store_text.first || text.second != store_text.second || had_statuses != has_statuses){
		store_text = text;
		had_statuses = has_statuses;
		put_text_bar(text.first, text.second);
		refresh_text_bar();
	}
}

void put_text_bar(std::string str, std::string right_str) {
	text_bar_gworld().setActive(false);
	auto& bar_gw = *ResMgr::graphics.get("textbar");
	rect_draw_some_item(bar_gw, rectangle(bar_gw), text_bar_gworld(), rectangle(bar_gw));
	clear_scale_aware_text(text_bar_gworld());
	TextStyle style;
	style.colour = ui::Color::White;
	style.font = FONT_BOLD;
	style.pointSize = 12;
	style.lineHeight = 12;
	rectangle to_rect = rectangle(text_bar_gworld());
	to_rect.top += 7;
	to_rect.left += 5;
	to_rect.right -= 5;

	size_t filled_on_right = 0;

	// the recast hint will replace status icons:
	if(!right_str.empty()){
		filled_on_right = string_length(" " + right_str, style);
		// Style has to be wrap to get right-alignment
		win_draw_string(text_bar_gworld(), to_rect, right_str, eTextMode::WRAP, style, true);
	}else if(!monsters_going){
		ui::Texture& status_gworld = *ResMgr::graphics.get("staticons");
		rectangle icon_rect = to_rect;
		icon_rect.top -= 2;
		icon_rect.left = to_rect.right - 15;
		icon_rect.width() = 12;
		icon_rect.height() = 12;
		for(auto next : univ.party.status) {
			const auto& statInfo = *next.first;
			if(next.second > 0) {
				rect_draw_some_item(status_gworld, get_stat_effect_rect(statInfo.icon), text_bar_gworld(), icon_rect, ui::BlendAlpha);
				icon_rect.offset(-15, 0);
				filled_on_right += 15;
			}
		}
	}
	
	// The recast hint and status icons will never take more than half the text bar. Give the name/AP/location string the rest.
	to_rect.right -= filled_on_right;
	win_draw_string(text_bar_gworld(), to_rect, str, eTextMode::ELLIPSIS, style);

	text_bar_gworld().setActive();
	text_bar_gworld().display();
}

void refresh_text_bar() {
	// The HUD remake: the old info strip is gone; the new status strip
	// (phase 2) replaces it.
}

// this is used for determinign whether to round off walkway corners
// right now, trying a restrictive rule (just cave floor and grass, mainly)
bool is_nature(short x, short y, unsigned short ground_t) {
	ter_num_t ter_type;
	
	ter_type = coord_to_ter((short) x,(short) y);
	return ground_t == univ.scenario.ter_types[ter_type].ground_type;
}

std::vector<location> forcecage_locs;
extern std::list<text_label_t> posted_labels;

//mode ... if 1, don't place on screen after redoing
// if 2, only redraw over active monst
void draw_terrain(short mode) {
	if(std::getenv("BOE_DEBUG_RENDER")) std::cerr << "draw_terrain mode=" << mode << std::endl;
	location sector_p_in,view_loc;
	char can_draw;
	ter_num_t spec_terrain;
	bool draw_frills = true;
	
	if(overall_mode == MODE_TALKING || overall_mode == MODE_SHOPPING || overall_mode == MODE_STARTUP)
		return;
	
	if(mode == 2) {
		if(current_working_monster < 0) return;
		supressing_some_spaces = true;
		for(short i = 0; i < 4; i++) ok_space[i].x = -1;
		if(current_working_monster >= 100) {
			for(short i = 0; i < univ.town.monst[current_working_monster - 100].x_width; i++)
				for(short j = 0; j < univ.town.monst[current_working_monster - 100].y_width; j++) {
					ok_space[i + 2 * j].x = univ.town.monst[current_working_monster - 100].cur_loc.x + i;
					ok_space[i + 2 * j].y = univ.town.monst[current_working_monster - 100].cur_loc.y + j;
					ok_space[i + 2 * j].x = ok_space[i + 2 * j].x - center.x + map_view().center_col;
					ok_space[i + 2 * j].y = ok_space[i + 2 * j].y - center.y + map_view().center_row;
				}
		}
		if(current_working_monster < 6) {
			ok_space[0] = univ.party[current_working_monster].combat_pos;
			ok_space[0].x = ok_space[0].x - center.x + map_view().center_col;
			ok_space[0].y = ok_space[0].y - center.y + map_view().center_row;
		}
		mode = 0;
	}
	
	int max_dim_x, max_dim_y;
	if(is_out()){
		max_dim_x = std::min<int>(univ.out.max_dim(), univ.scenario.outdoors[0][0]->max_dim() * univ.scenario.outdoors.width());
		max_dim_y = std::min<int>(univ.out.max_dim(), univ.scenario.outdoors[0][0]->max_dim() * univ.scenario.outdoors.height());
	}else {
		max_dim_x = max_dim_y = univ.town->max_dim();
	}

	for(short i = 0; i < map_view().cols; i++)
		for(short j = 0; j < map_view().rows; j++) {
			light_area[i][j] = 0;
		}
	
	
	sector_p_in.x = univ.party.outdoor_corner.x + univ.party.i_w_c.x;
	sector_p_in.y = univ.party.outdoor_corner.y + univ.party.i_w_c.y;
	
	if(is_town())
		view_loc = univ.party.town_loc;
	if(is_combat())
		view_loc = univ.party[univ.party.valid_index(univ.cur_pc) ? univ.cur_pc : first_active_pc()].combat_pos;
	
	for(short i = 0; i < map_view().cols; i++)
		for(short j = 0; j < map_view().rows; j++) {
			location where_draw =  (is_out()) ? univ.party.out_loc : center;
			where_draw.x += i - map_view().center_col;
			where_draw.y += j - map_view().center_row;
			if (where_draw.x < 0 || where_draw.y < 0 || where_draw.x >= max_dim_x || where_draw.y >= max_dim_y)
				continue;
			if(!(is_out()))
				light_area[i][j] = (is_town()) ? pt_in_light(view_loc,where_draw) : combat_pt_in_light(where_draw);
		}
	
	forcecage_locs.clear();
	for(short q = 0; q < map_view().cols; q++) {
		for(short r = 0; r < map_view().rows; r++) {
			location where_draw = (is_out()) ? univ.party.out_loc : center;
			where_draw.x += q - map_view().center_col;
			where_draw.y += r - map_view().center_row;
			if (where_draw.x < 0 || where_draw.y < 0 || where_draw.x >= max_dim_x || where_draw.y >= max_dim_y){
				// Out of bounds. Draw darkness
				draw_one_terrain_spot(q,r,-1);
				continue;
			}
			draw_frills = true;
			if(!is_out() && !univ.town.is_on_map(where_draw.x, where_draw.y)) {
				draw_frills = false;
				// Warning - this section changes where_draw
				if(where_draw.x < 0)
					where_draw.x = -1;
				if(where_draw.x > univ.town->max_dim() - 1)
					where_draw.x = univ.town->max_dim();
				if(where_draw.y < 0)
					where_draw.y = -1;
				if(where_draw.y > univ.town->max_dim() - 1)
					where_draw.y = univ.town->max_dim();
				if(can_see_light(view_loc,where_draw,sight_obscurity) < 5)
					can_draw = 1;
				else can_draw = 0;
				spec_terrain = 0;
			}
			else if(is_out()) {
				if(!univ.out.is_on_map(where_draw.x, where_draw.y))
					can_draw = 0;
				else {
					spec_terrain = univ.out[where_draw.x][where_draw.y];
					can_draw = 1;
				}
			}
			else if(is_combat()) {
				spec_terrain = univ.town->terrain(where_draw.x,where_draw.y);
				can_draw = 1;
			}
			else {
				spec_terrain = univ.town->terrain(where_draw.x,where_draw.y);
				can_draw = 1;
			}
			
			if(fog_lifted) can_draw = true;
			
			if((can_draw != 0) && (overall_mode != MODE_RESTING)) { // if can see, not a pit, and not resting
				eTrimType trim = univ.scenario.ter_types[spec_terrain].trim_type;
				
				// Finally, draw this terrain spot
				if(trim == eTrimType::WALKWAY){
					int trim = -1;
					unsigned short ground_t = univ.scenario.ter_types[spec_terrain].trim_ter;
					ter_num_t ground_ter = univ.scenario.get_ter_from_ground(ground_t);
					if(!loc_off_act_area(where_draw)) {
						if(is_nature(where_draw.x - 1,where_draw.y,ground_t)){ // check left
							if(is_nature(where_draw.x,where_draw.y - 1,ground_t)){ // check up
								if(is_nature(where_draw.x + 1,where_draw.y,ground_t)){ // check right
									if(is_nature(where_draw.x,where_draw.y + 1,ground_t)) // check down
										trim = 8;
									else trim = 4;
								}else if(is_nature(where_draw.x,where_draw.y + 1,ground_t)) // check down
									trim = 7;
								else trim = 1;
							}else if(is_nature(where_draw.x,where_draw.y + 1,ground_t)){ // check down
								if(is_nature(where_draw.x + 1,where_draw.y,ground_t)) // check right
									trim = 6;
								else trim = 0;
							}
						}else if(is_nature(where_draw.x,where_draw.y - 1,ground_t)){ // check up
							if(is_nature(where_draw.x + 1,where_draw.y,ground_t)){ // check right
								if(is_nature(where_draw.x,where_draw.y + 1,ground_t)) // check down
									trim = 5;
								else trim = 2;
							}
						}else if(is_nature(where_draw.x + 1,where_draw.y,ground_t)){ // check right
							if(is_nature(where_draw.x,where_draw.y + 1,ground_t)) // check down
								trim = 3;
						}
					}
					draw_one_terrain_spot(q,r,trim < 0 ? spec_terrain : ground_ter);
					if(trim >= 0)
						draw_trim(q,r,trim + 50,spec_terrain);
				}else if(spec_terrain == 65535) {
					draw_one_terrain_spot(q,r,-1);
				}else{
					current_ground = univ.scenario.get_ground_from_ter(spec_terrain);
					draw_one_terrain_spot(q,r,spec_terrain);
				}
			}
			else {  // Can't see. Place darkness.
				draw_one_terrain_spot(q,r,-1);
			}
			
			if((can_draw != 0) && (overall_mode != MODE_RESTING) && draw_frills)
				place_trim((short) q,(short) r,where_draw,spec_terrain);
//			if((is_town() && univ.town.is_spot(where_draw.x,where_draw.y)) ||
//			   (is_out() && univ.out.outdoors[univ.party.i_w_c.x][univ.party.i_w_c.y].special_spot[where_draw.x][where_draw.y]))
//				Draw_Some_Item(roads_gworld, calc_rect(6, 0), terrain_screen_gworld, loc(q,r), 1, 0);
			// TODO: Move draw_sfx, draw_items, draw_fields, draw_spec_items, etc to here
			
			if(is_town() || is_combat())
				draw_items(where_draw);
			if(is_out() && univ.out.is_road(where_draw.x,where_draw.y))
				place_road(q,r,where_draw,true);
			else if(is_town() && univ.town.is_road(where_draw.x, where_draw.y))
				place_road(q,r,where_draw,true);
			else place_road(q,r,where_draw,false);
			draw_fields(where_draw);
			//draw_monsters(where_draw);
			//draw_vehicles(where_draw);
			//if(is_combat) draw_pcs(where_draw); else draw_party(where_draw);
		}
	}
	
//	if((overall_mode != MODE_RESTING) && (!is_out()))
//		draw_sfx();
//
//	// Now place items
//	if((overall_mode > MODE_OUTDOORS) && (overall_mode != MODE_LOOK_OUTDOORS) && (overall_mode != MODE_RESTING))
//		draw_items();
//
//	// Now place fields
//	if((overall_mode != MODE_RESTING) && (!is_out())) {
//		draw_fields();
//		draw_spec_items();
//		}
//
	// Not camping. Place misc. stuff
	if(overall_mode != MODE_RESTING) {
		if(is_out())
			draw_outd_boats(univ.party.out_loc);
		else if((is_town()) || (which_combat_type == 1))
			draw_town_boat(center);
		draw_monsters();
	}
	
	if(is_out() || (is_town() && point_onscreen(univ.party.town_loc,center))
		|| (overall_mode == MODE_RESTING))
		draw_party_symbol(center);
	else if(overall_mode != MODE_LOOK_TOWN)
		draw_pcs(center);
	// Draw top half of forcecages (this list is populated by draw_fields)
	// TODO: Move into the above loop to eliminate global variable
	for(location fc_loc : forcecage_locs)
		Draw_Some_Item(*ResMgr::graphics.get("fields"),calc_rect(2,0),terrain_screen_gworld(),fc_loc,1,0);
	// Draw any posted labels, then clear them out
	clip_rect(terrain_screen_gworld(), {0, 0, map_view().tex_h(), map_view().tex_w()});
	for(text_label_t lbl : posted_labels)
		draw_text_label(lbl);
	undo_clip(terrain_screen_gworld());
	posted_labels.clear();
	
	// Now do the light mask thing
	apply_light_mask(false);
	
	terrain_screen_gworld().display();
	
	if(mode == 0) {
		redraw_terrain();
		draw_text_bar();
		if(is_combat())
			frame_active_pc(center);
		if(overall_mode == MODE_FANCY_TARGET)
			draw_targets(center);
	}
	supressing_some_spaces = false;
}


static ter_num_t get_ground_for_shore(ter_num_t ter){
	if(univ.scenario.ter_types[ter].block_horse) return current_ground;
	else if(univ.scenario.ter_types[ter].blocksMove()) return current_ground;
	else return ter;
}

void place_trim(short q,short r,location where,ter_num_t ter_type) {
	bool at_top = false,at_bot = false,at_left = false,at_right = false;
	location targ;
	
	// FIrst quick check ... if a pit or barrier in outdoor combat, no trim
	if((is_combat()) && (which_combat_type == 0) && (ter_type == 90))
		return;
	
	targ.x = q;
	targ.y = r;
	if(supressing_some_spaces && (targ != ok_space[0]) && (targ != ok_space[1]) &&
		(targ != ok_space[2]) && (targ != ok_space[3]))
		return;
	
	
	if(where.x == 0)
		at_left = true;
	if(where.y == 0)
		at_top = true;
	if((overall_mode == MODE_OUTDOORS) || (overall_mode == MODE_LOOK_OUTDOORS)) {
		if(where.x == static_cast<short>(univ.out.max_dim()) - 1)
			at_right = true;
		if(where.y == static_cast<short>(univ.out.max_dim()) - 1)
			at_bot = true;
	}
	else {
		// TODO: Shouldn't we subtract one here?
		// The outdoors case (above) does subtract 1, so one of them must be wrong...
		if(where.x == univ.town->max_dim())
			at_right = true;
		if(where.y == univ.town->max_dim())
			at_bot = true;
	}
	
	// First, trim for fluids
	if(is_fluid(ter_type)){
		short trim = get_fluid_trim(where, ter_type);
		if(trim != 0) {
			ter_num_t shore;
			if(trim & 2){ // upper right
				shore = coord_to_ter(where.x + 1, where.y - 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,5,shore);
			}if(trim & 8){ // lower right
				shore = coord_to_ter(where.x + 1, where.y + 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,7,shore);
			}if(trim & 32){ // lower left
				shore = coord_to_ter(where.x - 1, where.y + 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,6,shore);
			}if(trim & 128){ // upper left
				shore = coord_to_ter(where.x - 1, where.y - 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,4,shore);
			}if(trim & 1){ // top
				shore = coord_to_ter(where.x, where.y - 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,2,shore);
			}if(trim & 4){ // right
				shore = coord_to_ter(where.x + 1, where.y);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,1,shore);
			}if(trim & 16){ // bottom
				shore = coord_to_ter(where.x, where.y + 1);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,3,shore);
			}if(trim & 64){ // left
				shore = coord_to_ter(where.x - 1, where.y);
				shore = get_ground_for_shore(shore);
				draw_trim(q,r,0,shore);
			}
		}
	}
	
	if(is_wall(ter_type) && !at_top && !at_bot && !at_left && !at_right){
		//if(((ter_type >= 100) && (ter_type <= 137)) && !at_top &&
		//	!at_bot && !at_left && !at_right) {
		ter_num_t to_left = coord_to_ter(where.x - 1,where.y);
		ter_num_t above = coord_to_ter(where.x,where.y - 1);
		ter_num_t to_right = coord_to_ter(where.x + 1,where.y);
		ter_num_t below = coord_to_ter(where.x,where.y + 1);
		if(is_wall(to_left) && is_wall(above) && is_ground(to_right) && is_ground(below))
			draw_trim(q,r,11,to_right);
		
		if(is_wall(to_left) && is_wall(below) && is_ground(to_right) && is_ground(above))
			draw_trim(q,r,9,to_right);
		
		if(is_wall(to_right) && is_wall(above) && is_ground(to_left) && is_ground(below))
			draw_trim(q,r,10,to_left);
		
		if(is_wall(to_right) && is_wall(below) && is_ground(to_left) && is_ground(above))
			draw_trim(q,r,8,to_left);
		
		if(is_ground(to_left) && is_ground(above) && is_ground(to_right) && is_wall(below)) {
			draw_trim(q,r,8,to_right);
			draw_trim(q,r,9,to_right);
		}
		
		if(is_wall(to_left) && is_ground(below) && is_ground(to_right) && is_ground(above)) {
			draw_trim(q,r,9,to_right);
			draw_trim(q,r,11,to_right);
		}
		
		if(is_ground(to_right) && is_wall(above) && is_ground(to_left) && is_ground(below)) {
			draw_trim(q,r,10,to_left);
			draw_trim(q,r,11,to_left);
		}
		
		if(is_wall(to_right) && is_ground(below) && is_ground(to_left) && is_ground(above)) {
			draw_trim(q,r,8,to_left);
			draw_trim(q,r,10,to_left);
		}
		
		if(is_ground(to_right) && is_ground(below) && is_ground(to_left) && is_ground(above)) {
			draw_trim(q,r,8,to_left);
			draw_trim(q,r,9,to_right);
			draw_trim(q,r,10,to_left);
			draw_trim(q,r,11,to_right);
		}
		//	}
	}
}

static void init_trim_mask(std::unique_ptr<ui::Texture>& mask, rectangle src_rect) {
	static ui::RenderTexture render;
	static bool init = false;
	if(!init){
		render.create(28, 36);
		init = true;
	}
	rectangle dest_rect;
	dest_rect.top = src_rect.top % 36;
	dest_rect.bottom = (src_rect.bottom - 1) % 36 + 1;
	dest_rect.left = src_rect.left % 28;
	dest_rect.right = (src_rect.right - 1) % 28 + 1;
	render.create(28, 36);
	render.clear(ui::Color::White);
	rect_draw_some_item(*ResMgr::graphics.get("trim"), src_rect, render, dest_rect);
	// render.display(); // Using it as a mask, we don't need to flip
	mask.reset(new ui::Texture);
	mask->create(28, 36);
	mask->update(render.getTexture().copyToImage());
}

//which_trim is 3 -> drawing wall trim -> might shift down if ground is grass
//short which_mode;  // 0 top 1 bottom 2 left 3 right 4 up left 5 up right 6 down right 7 down left
void draw_trim(short q,short r,short which_trim,ter_num_t ground_ter) {
	// which_trim
	// 0 - left, 1 - right, 2 - top, 3 - bottom, 4 - tl, 5 - tr, 6 - bl, 7 - br
	// 8 - wall tl, 9 - wall tr, 10 - wall bl, 11 - wall br
	// 50 - walkway bl, 51 - walkway tl, 52 - walkway tr, 53 - walkway br
	// 54 - walkway top, 55 - walkway right, 56 - walkway bottom, 57 - walkway left
	// 58 - lone walkway
	static rectangle trim_rects[12] = {
		{0,0,36,14}, {0,0,36,14},
		{0,0,18,28}, {0,0,18,28},
		{0,0,18,14}, {0,0,18,14}, {0,0,18,14}, {0,0,18,14},
		{0,0,18,14}, {0,0,18,14}, {0,0,18,14}, {0,0,18,14},
	};
	static rectangle walkway_rects[9] = {
		{0,0,36,28}, {0,0,36,28}, {0,0,36,28}, {0,0,36,28},
		{0,0,36,28}, {0,0,36,28}, {0,0,36,28}, {0,0,36,28},
		{0,0,36,28},
	};
	static std::unique_ptr<ui::Texture> trim_masks[12], walkway_masks[9];
	rectangle from_rect = {0,0,36,28},to_rect;
	std::shared_ptr<const ui::Texture> from_gworld;
	ui::Texture* mask;
	static bool inited = false;
	if(!inited){
		inited = true;
		trim_rects[1].offset(14,0);
		trim_rects[2].offset(28,0);
		trim_rects[3].offset(28,18);
		trim_rects[4].offset(56,0);
		trim_rects[5].offset(70,0);
		trim_rects[6].offset(56,18);
		trim_rects[7].offset(70,18);
		trim_rects[8].offset(84,0);
		trim_rects[9].offset(98,0);
		trim_rects[10].offset(84,18);
		trim_rects[11].offset(98,18);
		for(short i = 0; i < 12; i++) trim_rects[i].offset(112,36);
		for(short i = 0; i < 8 ; i++) walkway_rects[i].offset((i%4)*28,(i/4)*36);
		walkway_rects[8].offset(196,0);
	}
	ui::Color test_color = {0,0,0}, store_color;
	
	location targ;
	targ.x = q;
	targ.y = r;
	if(supressing_some_spaces && (targ != ok_space[0]) && (targ != ok_space[1]) &&
		(targ != ok_space[2]) && (targ != ok_space[3]))
		return;

	unsigned short pic = univ.scenario.ter_types[ground_ter].picture;
	if(pic < 960){
		int which_sheet = pic / 50;
		from_gworld = &ResMgr::graphics.get("ter" + std::to_string(1 + which_sheet));
		pic %= 50;
		from_rect.offset(28 * (pic % 10), 36 * (pic / 10));
	}else if(pic < 1000){
		from_gworld = &ResMgr::graphics.get("teranim");
		pic -= 960;
		from_rect.offset(112 * (pic / 5),36 * (pic % 5));
	}else{
		pic %= 1000;
		graf_pos_ref(from_gworld, from_rect) = spec_scen_g.find_graphic(pic);
	}
	if(which_trim < 50) {
		if(!trim_masks[which_trim])
			init_trim_mask(trim_masks[which_trim], trim_rects[which_trim]);
		mask = trim_masks[which_trim].get();
	} else {
		int which = which_trim - 50;
		if(!walkway_masks[which])
			init_trim_mask(walkway_masks[which], walkway_rects[which]);
		mask = walkway_masks[which].get();
	}
	to_rect = coord_to_rect(q,r);
	
	rect_draw_some_item(*from_gworld, from_rect, *mask, terrain_screen_gworld(), to_rect);
}


static bool extend_road_terrain(int x, int y) {
	if(is_out() && univ.out.is_road(x,y))
	   return true;
	if(is_town() && univ.town.is_road(x,y))
		return true;
	ter_num_t ter = coord_to_ter(x,y);
	eTrimType trim = univ.scenario.ter_types[ter].trim_type;
	eTerSpec spec = univ.scenario.ter_types[ter].special;
	ter_num_t flag = univ.scenario.ter_types[ter].flag1;
	if(trim == eTrimType::CITY || trim == eTrimType::WALKWAY)
		return true;
	if(spec == eTerSpec::BRIDGE)
		return true;
	if(spec == eTerSpec::TOWN_ENTRANCE && trim != eTrimType::NONE)
		return true; // cave entrance, most likely
	if(spec == eTerSpec::UNLOCKABLE || spec == eTerSpec::CHANGE_WHEN_STEP_ON)
		return true; // closed door, possibly locked; or closed portcullis
	if(spec == eTerSpec::CHANGE_WHEN_USED && univ.scenario.ter_types[flag].special == eTerSpec::CHANGE_WHEN_STEP_ON && univ.scenario.ter_types[flag].flag1 == ter)
		return true; // open door (I think) TODO: Verify this works
	if(spec == eTerSpec::LOCKABLE)
		return true; // open portcullis (most likely)
	return false;
}

static bool can_build_roads_on(ter_num_t ter) {
	if(impassable(ter)) return false;
	if(univ.scenario.ter_types[ter].special == eTerSpec::BRIDGE) return false;
	return true;
}

static bool connect_roads(ter_num_t ter){
	if(ter >= univ.scenario.ter_types.size()) return false;
	eTrimType trim = univ.scenario.ter_types[ter].trim_type;
	eTerSpec spec = univ.scenario.ter_types[ter].special;
	if(trim == eTrimType::CITY)
		return true;
	if(spec == eTerSpec::TOWN_ENTRANCE && trim != eTrimType::NONE)
		return true; // cave entrance, most likely
	return false;
}

void place_road(short q,short r,location where,bool here) {
	rectangle to_rect;
	static const rectangle road_rects[5] = {
		{76,28,80,41},	// horizontal partial
		{72,60,90,64},	// vertical partial
		{72,28,75,56},	// horizontal full
		{72,56,108,60},	// vertical full
		{80,28,84,32},	// central spot
	};
	static const rectangle road_dest_rects[7] = {
		{0,12,18,16},	// top
		{16,15,20,28},	// right
		{18,12,36,16},	// bottom
		{16,0,20,13},	// left
		{0,12,36,16},	// top + bottom
		{16,0,20,28},	// right + left
		{16,12,20,16},	// central spot
	};
	
	ui::Texture& roads_gworld = *ResMgr::graphics.get("fields");
	
	if(here){
		to_rect = road_dest_rects[6];
		to_rect.offset(13 + q * 28,13 + r * 36);
		rect_draw_some_item(roads_gworld, road_rects[4], terrain_screen_gworld(), to_rect);
		
		if((where.y == 0) || extend_road_terrain(where.x, where.y - 1)) {
			to_rect = road_dest_rects[0];
			to_rect.offset(13 + q * 28,13 + r * 36);
			rect_draw_some_item (roads_gworld, road_rects[1], terrain_screen_gworld(), to_rect);
		}
		
		if(((is_out()) && (where.x == static_cast<short>(univ.out.max_dim()) - 1)) || (!(is_out()) && (where.x == univ.town->max_dim() - 1))
			|| extend_road_terrain(where.x + 1, where.y)) {
			to_rect = road_dest_rects[1];
			to_rect.offset(13 + q * 28,13 + r * 36);
			rect_draw_some_item (roads_gworld, road_rects[0], terrain_screen_gworld(), to_rect);
		}
		
		if(((is_out()) && (where.y == static_cast<short>(univ.out.max_dim()) - 1)) || (!(is_out()) && (where.y == univ.town->max_dim() - 1))
			|| extend_road_terrain(where.x, where.y + 1)) {
			to_rect = road_dest_rects[2];
			to_rect.offset(13 + q * 28,13 + r * 36);
			rect_draw_some_item (roads_gworld, road_rects[1], terrain_screen_gworld(), to_rect);
		}
		
		if((where.x == 0) || extend_road_terrain(where.x - 1, where.y)) {
			to_rect = road_dest_rects[3];
			to_rect.offset(13 + q * 28,13 + r * 36);
			rect_draw_some_item (roads_gworld, road_rects[0], terrain_screen_gworld(), to_rect);
		}
	}
}

void draw_rest_screen() {
	eGameMode store_mode;
	
	store_mode = overall_mode;
	overall_mode = MODE_RESTING;
	
	for(int q = 0; q < map_view().cols; q++) {
		for(int r = 0; r < map_view().rows; r++) {
			draw_one_terrain_spot(q,r,-1);
		}
	}
	draw_party_symbol(center);
	terrain_screen_gworld().display();
	
	overall_mode = store_mode ;
}

// mode
//   if 100, force
// type
//   0 - flame 1 - magic 2 - poison 3 - blood 4 - cold 5 - unblockable 6 - acid
// sound
//   negative - pass sound explicitly
//   0 or more: use lookup
//      0 - normal ouch  1 - small sword  2 - loud sword
//      3 - pole  4 - club  5 - fireball hit  6 - squish  7 - cold
//      8 - acid  9 - claw  10 - bite  11 - slime  12 - zap  13 - missile hit
void boom_space(location where,short mode,short type,short damage,short sound) {
	const map_view_t& mv = map_view();
	location where_draw(mv.center_col,mv.center_row);
	rectangle source_rect = {0,0,36,28},text_rect,dest_rect = {13,13,49,41},store_rect;
	short x_adj = 0,y_adj = 0;
	short sound_lookup[20] = {
		97,69,70,71,72, 73,55,75,42,86,
		87,88,89,98,0, 0,0,0,0,0};
	short sound_to_play = sound < 0 ? -sound : sound_lookup[sound];
	
	//sound_key = type / 10;
	//type = type % 10;
	
//	if((cartoon_happening) && (anim_step < 140))
//		return;
	if((mode != 100) && (party_can_see(where) == univ.party.size()))
		return;
	if(type < 0 || type > 6)
		return;
	if((boom_anim_active) && (type != 3))
		return;
	
	display().use_native_view();
	put_background();
	draw_terrain();

	// Redraw terrain in proper position
	if(((!point_onscreen(center,where) && is_combat()))
		) {
		play_sound(sound_to_play);
		
		return;
	}
	else if(is_combat()) {
		if(which_combat_type == 1)
			draw_terrain(0);
		else draw_terrain(0);
	}
	else if(fast_bang < 2) {
		draw_terrain(0);
		if(fast_bang == 1)
			fast_bang = 2;
	}
	refresh_stat_areas(0);
	
	where_draw.x = where.x - center.x + mv.center_col;
	where_draw.y = where.y - center.y + mv.center_row;
//	source_rect.left += 28 * type;
//	source_rect.right += 28 * type;
	
	// adjust for possible big monster
	if(iLiving* who = univ.target_there(where, TARG_MONST)) {
		cCreature* monst = dynamic_cast<cCreature*>(who);
		x_adj += 14 * (monst->x_width - 1);
		y_adj += 18 * (monst->y_width - 1);
	}
	dest_rect.offset(where_draw.x * 28,where_draw.y * 36);
	source_rect = store_rect = dest_rect;
	dest_rect.offset(x_adj,y_adj);
	dest_rect &= mv.tex_rect();
	
	dest_rect = mv.tex_to_screen(dest_rect);
	
	source_rect.offset(-store_rect.left + 28 * type,-store_rect.top);
	rect_draw_some_item(*ResMgr::graphics.get("booms"),source_rect,mainPtr(),dest_rect,ui::BlendAlpha);
	
	bool showed_damage = damage > 0 && dest_rect.right - dest_rect.left >= 28 && dest_rect.bottom - dest_rect.top >= 36;
	if(showed_damage) {
		TextStyle style;
		style.lineHeight = 20;
		text_rect = dest_rect;
		text_rect.top += 26;
		text_rect.height() = 20;
		std::string dam_str = std::to_string(damage);
		style.colour = ui::Color::White;
		text_rect.offset(-1,-1);
		win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
		text_rect.offset(2,2);
		win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
		style.colour = ui::Color::Black;
		text_rect.offset(-1,-1);
		win_draw_string(mainPtr(),text_rect,dam_str,eTextMode::CENTRE,style);
	}
	hud().set_game_mode(overall_mode);
	hud().draw(mainPtr());
	display().present();
	bool skip_boom_delay = get_bool_pref("SkipBoomDelay");
	// The boom used to stay on screen because play_sound() blocked for the
	// length of the sound. Now that sound is fire-and-forget, hold the frame for
	// the sound's duration explicitly - still without blocking the event loop.
	ui::Time boom_hold = play_sound((skip_boom_delay?-1:1)*sound_to_play);
	
	if(!skip_boom_delay) {
		// The damage number has to be readable, and reading it is the whole
		// point of the pause: hold for the sound's length, but never less than
		// half a second. Without the floor the pacing collapses when the sound
		// is short (squish/acid) or sound is switched off entirely.
		//
		// One impact can produce several booms - a fireball draws a number for
		// every monster in its radius, one after another. Giving each of those
		// the full half second makes area spells crawl, so only the first boom of
		// a burst gets the full hold; the rest get enough to register.
		constexpr ui::Int64 burst_window_us = 750000;
		const ui::Time burst_hold = ui::milliseconds(200);
		static ui::Clock boom_clock;
		static ui::Int64 last_boom_us = -4000000;
		ui::Int64 now_us = boom_clock.getElapsedTime().asMicroseconds();
		// If no number was actually drawn there is nothing to read, so fall back
		// to the sound's own length instead of adding a pointless wait.
		ui::Time min_readable = showed_damage ? ui::milliseconds(500) : ui::Time();
		if(showed_damage && now_us - last_boom_us < burst_window_us)
			min_readable = burst_hold;
		last_boom_us = now_us;
		if(boom_hold < min_readable) boom_hold = min_readable;
		wait_frames(boom_hold);
	}
	redraw_terrain();
	if(is_combat())
		frame_active_pc(center);
}

// dir = 0 - down, 1 - left, 2 - right, 3 - up, 4 - down/left, 5 - up/left, 6 - up/right, 7 - down/right
// pos = row or column to centre the arrow in, range 0..8, ignored for dir >= 4
void redraw_terrain() {
	if(std::getenv("BOE_DEBUG_RENDER")) std::cerr << "redraw_terrain" << std::endl;
	display().use_native_view();
	rectangle dest = {0, 0, map_view().window_h, map_view().window_w};
	rect_draw_some_item(terrain_screen_gworld().getTexture(), map_view().visible_tex_rect(), mainPtr(), dest);
	apply_light_mask(true);
}


void draw_targets(location center) {
	if(!univ.party.is_alive())
		return;
	const rectangle src_rect{0,46,12,58};
	
	ui::Texture& src_gworld = *ResMgr::graphics.get("invenbtns");
	for(short i = 0; i < 8; i++)
		if((spell_targets[i].x != -1) && (point_onscreen(center,spell_targets[i]))) {
			rectangle dest_rect = coord_to_rect(spell_targets[i].x - center.x + map_view().center_col,spell_targets[i].y - center.y + map_view().center_row);
			dest_rect.inset(8,12);
			dest_rect = map_view().tex_to_screen(dest_rect);
			rect_draw_some_item(src_gworld,src_rect,mainPtr(),dest_rect,ui::BlendAlpha);
		}
}

//mode;  // 0 - red   1 - green
void frame_space(location where,short mode,short width,short height) {
	location where_put;
	rectangle to_frame;
	
	if(!map_view_t::offset_on_view(where.x - center.x, where.y - center.y))
		return;
	
	where_put.x = where.x - center.x + map_view().center_col;
	where_put.y = where.y - center.y + map_view().center_row;
	
	to_frame.top = 13 + where_put.y * 36;
	to_frame.left = 13 + where_put.x * 28;
	to_frame.bottom = 49 + where_put.y * 36 + 36 * (height - 1);
	to_frame.right = 41 + where_put.x * 28 + 28 * (width - 1);
	to_frame = map_view().tex_to_screen(to_frame);
	
	frame_roundrect(mainPtr(), to_frame, 8, (mode == 0) ? Colours::RED : Colours::GREEN);
}


void erase_spot(short i,short j) {
	rectangle to_erase;
	
	to_erase = map_view().tex_to_screen(coord_to_rect(i,j));
	fill_rect(mainPtr(), to_erase, ui::Color::Black);
	
}

void draw_targeting_line() {
	location which_space,store_loc;
	rectangle target_rect;
	location from_loc;
	
	location where_curs = mouse_window_coords();

	if(overall_mode >= MODE_COMBAT)
		from_loc = univ.current_pc().combat_pos;
	else from_loc = univ.party.town_loc;
	extern bool targeting_line_visible;
	if(targeting_line_visible && ((overall_mode == MODE_SPELL_TARGET) || (overall_mode == MODE_FIRING) || (overall_mode == MODE_THROWING) || (overall_mode == MODE_FANCY_TARGET)
		|| ((overall_mode == MODE_TOWN_TARGET) && (current_pat[4][4] != 0)))) {
		
		if(mouse_to_terrain_coords(which_space, false)) {
			int xOff = from_loc.x - center.x + map_view().center_col;
			int yOff = from_loc.y - center.y + map_view().center_row;
			int xBound = map_view().tex_to_screen(location(13 + 14 + 28 * xOff, 13 + 18 + 36 * yOff)).x;
			int yBound = map_view().tex_to_screen(location(13 + 14 + 28 * xOff, 13 + 18 + 36 * yOff)).y;
			
			if((can_see_light(from_loc,which_space,sight_obscurity) < 5)
				&& (dist(from_loc,which_space) <= current_spell_range)) {
				display().use_native_view();
				location curs_native = display().mouse_position();
				clip_rect(mainPtr(), rectangle(0, 0, map_view().window_h, map_view().window_w));
				draw_line(mainPtr(), curs_native, location(xBound, yBound), 4, {128,128,128}, ui::BlendAdd);
				
				// Now place targeting pattern
				for(short i = 0; i < 9; i++)
					for(short j = 0; j < 9; j++) {
						store_loc.x = center.x + i - 4;
						store_loc.y = center.y + j - 4;
						if((abs(store_loc.x - which_space.x) <= 4) &&
							(abs(store_loc.y - which_space.y) <= 4) &&
							(current_pat[store_loc.x - which_space.x + 4][store_loc.y - which_space.y + 4] != 0)) {
							// `i,j` are offsets in the 9x9 action area, not texture indices.
							// Convert through the live map view so the frame lands on the
							// tile under the cursor instead of near the texture origin.
							location target_tile = {
								i - 4 + map_view().center_col,
								j - 4 + map_view().center_row
							};
							target_rect = coord_to_rect(target_tile.x, target_tile.y);
							target_rect.inset(2, 2);
							target_rect = map_view().tex_to_screen(target_rect);
							frame_rect(mainPtr(), target_rect, ui::Color::White);
							target_rect.inset(-5,-5);
							
							// Now place number of shots left, if drawing center of target
							if((overall_mode == MODE_FANCY_TARGET) && (store_loc.x - which_space.x + 4 == 4)
								&& (store_loc.y - which_space.y + 4 == 4)) {
								TextStyle style;
								style.colour = ui::Color::White;
								style.lineHeight = 24;
								const char chr[2] = {static_cast<char>(num_targets_left + '0')};
								int x = ((target_rect.left + target_rect.right) / 2) - 6;
								int y = (target_rect.top + target_rect.bottom) / 2;
								win_draw_string(mainPtr(), rectangle(y, x, y + 24, x + 24), chr, eTextMode::CENTRE, style);
							}
							
						}
					}
				
				display().use_design_view();
				undo_clip(mainPtr());
			}
		}
	}
}

void redraw_partial_terrain(rectangle redraw_rect) {
	rectangle from_rect;
	
	from_rect = redraw_rect;
	
	// as rect_draw_some_item will shift redraw_rect before drawing, we need to compensate
	redraw_rect.offset(5,5);
	
	rect_draw_some_item(terrain_screen_gworld().getTexture(),from_rect,mainPtr(),redraw_rect);
	
}

// debug_show_texture() lives in the client layer now (client/display.hpp); its
// only caller here is commented out.
