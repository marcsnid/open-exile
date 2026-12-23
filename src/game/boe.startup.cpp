
#include "client/display.hpp"
#include "boe.global.hpp"

#include "gamedef/game_def.hpp"
#include "universe/universe.hpp"
#include "boe.newgraph.hpp"
#include "boe.graphics.hpp"
#include "boe.fileio.hpp"
#include "boe.actions.hpp"
#include "boe.dlgutil.hpp"
#include "boe.text.hpp"
#include "boe.graphutil.hpp"
#include "boe.items.hpp"
#include "boe.party.hpp"
#include "boe.main.hpp"
#include "sounds.hpp"
#include "fileio/fileio.hpp"
#include "dialogxml/dialogs/choicedlog.hpp"
#include "dialogxml/dialogs/dialog.hpp"
#include "dialogxml/dialogs/dialog_host.hpp"
#include "dialogxml/modern/modern.hpp"
#include "gfx/imgui_layer.hpp"
#include "imgui.h"
#include "tools/keymods.hpp"
#include "tools/winutil.hpp"
#include "boe.menus.hpp"
#include "mathutil.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "tools/prefs.hpp"
#include "tools/cursors.hpp"
#include "gfx/render_image.hpp"
#include "tools/enum_map.hpp"
#include "replay.hpp"
#include "tools/stringutil.hpp"

#include <vector>
using std::vector;

extern bool party_in_memory;
extern bool All_Done;
extern long register_flag;
extern cUniverse univ;
extern eGameMode overall_mode;

void perform_startup_action(eStartButton btn, eKeyMod mods);

// The pure logic of the startup menu buttons, with no drawing at all. The
// legacy click handler does its own recording, cosmetics, and repainting
// around this.
static bool modern_startup_imgui = false;
static eStartButton modern_startup_pending = MAX_eStartButton;

bool startup_menu_is_modern() {
	return composited_dialogs();
}

void end_modern_startup() {
	if(modern_startup_imgui) {
		boe::gfx::imgui_layer::set_active(false);
		modern_startup_imgui = false;
	}
}

static void handle_modern_startup_button(eStartButton btn) {
	if(recording) {
		std::map<std::string, std::string> info;
		info["btn"] = startup_button_names[btn];
		info["mods"] = util::lexical_cast<std::string>(current_key_mod());
		record_action("startup_button_click", info);
	}
	play_sound(37, time_in_ticks(5));
	perform_startup_action(btn, current_key_mod());
	if(overall_mode != MODE_STARTUP)
		end_modern_startup();
}

static ui::Texture& startup_noise_texture() {
	static ui::Texture texture;
	static bool ready = false;
	if(ready) return texture;
	constexpr int N = 512;
	ui::Image image;
	image.create(N, N);
	auto hash = [](int x, int y) {
		unsigned h = static_cast<unsigned>(x) * 374761393u
			+ static_cast<unsigned>(y) * 668265263u;
		h = (h ^ (h >> 13)) * 1274126177u;
		h ^= h >> 16;
		return static_cast<float>(h & 0xFFFFu) / 65535.0f;
	};
	auto fade = [](float t) { return t * t * (3.0f - 2.0f * t); };
	auto value_noise = [&](float x, float y) {
		int xi = static_cast<int>(std::floor(x));
		int yi = static_cast<int>(std::floor(y));
		float tx = fade(x - xi), ty = fade(y - yi);
		float a = hash(xi, yi), b = hash(xi + 1, yi);
		float c = hash(xi, yi + 1), d = hash(xi + 1, yi + 1);
		return (a * (1 - tx) + b * tx) * (1 - ty) + (c * (1 - tx) + d * tx) * ty;
	};
	for(int y = 0; y < N; y++) {
		for(int x = 0; x < N; x++) {
			float n = 0.55f * value_noise(x / 96.0f, y / 96.0f)
				+ 0.30f * value_noise(x / 40.0f, y / 40.0f)
				+ 0.15f * value_noise(x / 15.0f, y / 15.0f);
			float grain = (hash(x + 911, y + 577) - 0.5f) * 10.0f;
			float v = n * 34.0f + grain;
			int r = std::clamp(72 + static_cast<int>(v), 0, 255);
			int g = std::clamp(59 + static_cast<int>(v * 0.78f), 0, 255);
			int b = std::clamp(45 + static_cast<int>(v * 0.58f), 0, 255);
			image.setPixel(x, y, ui::Color(r, g, b, 255));
		}
	}
	texture.loadFromImage(image);
	texture.setSmooth(true);
	ready = true;
	return texture;
}

void draw_modern_startup_background() {
	if(!startup_menu_is_modern()) return;
	ui::Texture& texture = startup_noise_texture();
	rectangle dest = rectangle(mainPtr());
	rect_draw_some_item(texture, rectangle(texture), mainPtr(), dest);
}

void draw_modern_startup() {
	if(!startup_menu_is_modern()) return;
	// A modal dialog is already drawing the frame; don't start a nested ImGui
	// frame while it repaints the background.
	if(cDialog::anyOpen() || moddlg::dialogs_open()) return;
	if(!modern_startup_imgui) {
		boe::gfx::imgui_layer::set_active(true);
		modern_startup_imgui = true;
	}

	ImGuiIO& io = ImGui::GetIO();
	boe::gfx::imgui_layer::new_frame();
	ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
		IM_COL32(0, 0, 0, 45));
	const ImGuiStyle& st = ImGui::GetStyle();
	float sf = ImGui::GetFontSize() / 16.0f;
	float width = std::min(560.0f * sf, std::max(320.0f, io.DisplaySize.x - 80.0f * sf));
	ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
		ImGuiCond_Always, ImVec2(0.5f, 0.5f));
	ImGui::SetNextWindowSize(ImVec2(width, 0.0f), ImGuiCond_Always);
	ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize
		| ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse
		| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
	ImGui::Begin("##mainmenu", nullptr, flags);

	float title_size = st.FontSizeBase * 2.3f;
	const char* title = current_game_def().title.c_str();
	ImGui::PushFont(nullptr, title_size);
	float title_w = ImGui::CalcTextSize(title).x;
	ImGui::SetCursorPosX((width - title_w) * 0.5f);
	ImGui::TextUnformatted(title);
	ImGui::PopFont();
	if(!current_game_def().version.empty()) {
		std::string version = "v" + current_game_def().version;
		float version_w = ImGui::CalcTextSize(version.c_str()).x;
		ImGui::SetCursorPosX((width - version_w) * 0.5f);
		ImGui::TextDisabled("%s", version.c_str());
	}
	if(party_in_memory) {
		std::string group_name;
		if(!univ.file.empty())
			group_name = univ.file.stem().string();
		else if(univ.party.size() > 0)
			group_name = univ.party[0].name;
		if(!group_name.empty()) {
			std::string loaded = "Loaded Group: " + group_name;
			float loaded_w = ImGui::CalcTextSize(loaded.c_str()).x;
			ImGui::SetCursorPosX((width - loaded_w) * 0.5f);
			ImGui::TextDisabled("%s", loaded.c_str());
		}
	}
	ImGui::Spacing();
	ImGui::Separator();
	ImGui::Spacing();

	auto menu_button = [&](const char* label, eStartButton btn, ImVec4 colour) {
		ImGui::PushStyleColor(ImGuiCol_Button, colour);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
			ImVec4(std::min(1.0f, colour.x + 0.12f), std::min(1.0f, colour.y + 0.12f),
				std::min(1.0f, colour.z + 0.12f), 1.0f));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive,
			ImVec4(colour.x * 0.82f, colour.y * 0.82f, colour.z * 0.82f, 1.0f));
		if(ImGui::Button(label, ImVec2(-FLT_MIN, 50.0f * sf)))
			modern_startup_pending = btn;
		ImGui::PopStyleColor(3);
		ImGui::Spacing();
	};
	ImVec4 gray = ImVec4(56 / 255.0f, 60 / 255.0f, 70 / 255.0f, 1.0f);
	menu_button("Load Game", STARTBTN_LOAD, gray);
	menu_button("New Party", STARTBTN_NEW, gray);
	menu_button("Start Scenario", STARTBTN_JOIN, gray);
	ImGui::Separator();
	ImGui::Spacing();
	menu_button("Quit", static_cast<eStartButton>(-1), ImVec4(46 / 255.0f, 48 / 255.0f, 56 / 255.0f, 1.0f));

	ImGui::End();
	boe::gfx::imgui_layer::end_frame();

	if(modern_startup_pending != MAX_eStartButton) {
		eStartButton btn = modern_startup_pending;
		modern_startup_pending = MAX_eStartButton;
		if(static_cast<int>(btn) < 0)
			handle_quit_event();
		else
			handle_modern_startup_button(btn);
	}
	if(All_Done)
		end_modern_startup();
}

void perform_startup_action(eStartButton btn, eKeyMod mods) {
	std::string scen_name;
	bool force_party = false;

	switch(btn) {
		case STARTBTN_LOAD:
			do_load();
			break;
			
		case STARTBTN_NEW:
			start_new_game();
			set_cursor(sword_curs);
			break;
			
		case STARTBTN_PREFS:
			// pass false so another action is not recorded (the start button action is enough)
			pick_preferences(false);
			break;
		
		case STARTBTN_TUTORIAL:
			start_tutorial();
			break;
			
		case STARTBTN_SCROLL: case MAX_eStartButton:
			// These aren't buttons
			break;
			
		case STARTBTN_JOIN:
			if(!party_in_memory) {
				if(mod_contains(mods, mod_alt)) {
					// This is a special case fix for issue #476:
					kb.flushModifiers();

					force_party = true;
					start_new_game(true);
				} else {
					cChoiceDlog("need-party").show();
					break;
				}
			}
			
			auto scen = pick_a_scen();
			if(scen.file.empty()) {
				if(force_party)
					party_in_memory = false;
				break;
			}
			if(scen.prog_make_ver[0] > 2 || scen.prog_make_ver[1] > 0) {
				if(force_party)
					party_in_memory = false;
				cChoiceDlog("scen-version-mismatch").show();
				break;
			}
			scen_name = scen.file;
			put_party_in_scen(scen_name, false, true);
			if(force_party && scen_name != univ.party.scen_name)
				party_in_memory = false;
			break;
	}
}


static void handle_splash_events(cFramerateLimiter& fps_limiter) {
	ui::Event event;
	while(display().poll_event(event)) {
		if(event.type == ui::Event::GainedFocus || event.type == ui::Event::MouseMoved)
			set_cursor(sword_curs);
	}
	fps_limiter.frame_finished();
}

static rectangle view_rect() {
	ui::Vector2f size = display().get_design_view().getSize();
	return rectangle(0, 0, size.y, size.x);
}

void show_logo(cFramerateLimiter& fps_limiter) {
	// The spiderweb logo displays regardless of "show startup splash."
	// However, when testing via replays this wastes a LOT of time
	// cumulatively. So I've made it skippable in replay mode.
	if(replaying && !get_int_pref("ShowStartupSplash", true)) return;

	rectangle whole_window = view_rect();
	
	if(get_int_pref("DisplayMode") != 5)
		hideMenuBar();
	
	double ui_scale = get_ui_scale();
	if(ui_scale < 1) ui_scale = 1;
	rectangle logo_from = {0, 0, int(ui_scale *350), int(ui_scale * 350)};
	logo_from.offset((whole_window.right - logo_from.right) / 2,(whole_window.bottom - logo_from.bottom) / 2);
	ui::Texture& pict_to_draw = *ResMgr::graphics.get("spidlogo", true);
	
	play_sound(-95);
	while(sound_going(95)) {
		draw_splash(pict_to_draw, mainPtr(), logo_from);
		handle_splash_events(fps_limiter);
	}
	if(!get_int_pref("ShowStartupSplash", true)) {
		ui::Time delay = time_in_ticks(60);
		ui::Clock timer;
		while(timer.getElapsedTime() < delay)
			handle_splash_events(fps_limiter);
	}
}

void plop_fancy_startup(cFramerateLimiter& fps_limiter) {
	rectangle whole_window = view_rect();

	float ui_scale = get_ui_scale();
	if (ui_scale<1) ui_scale=1;
	rectangle from_rect;
	rectangle intro_from = {0, 0, int(ui_scale * 480), int(ui_scale * 640)};
	ui::Time delay = time_in_ticks(220);
	intro_from.offset((whole_window.right - intro_from.right) / 2,(whole_window.bottom - intro_from.bottom) / 2);
	// Each game profile can provide its own splash art and startup music;
	// fall back to the classic Blades of Exile ones.
	std::string splash_name = current_game_def().splash.empty() ? std::string("startsplash") : current_game_def().splash;
	ui::Texture& pict_to_draw = *ResMgr::graphics.get(splash_name, true);
	
	if(current_game_def().startup_music.empty())
		play_sound(-22);
	else
		play_sound(current_game_def().startup_music);
	ui::Clock timer;
	
	while(timer.getElapsedTime() < delay) {
		draw_splash(pict_to_draw, mainPtr(), intro_from);
		handle_splash_events(fps_limiter);
	}
}

/*
void start_game () {
	init_party(0);
	
	setup_outdoors(party.p_loc);
	
	load_area_graphics();
	
	draw_main_screen();
	
	in_startup_mode = false;
	
	adjust_monst_menu();
	adjust_spell_menus();
	
}*/
