//
//  imgui_layer.cpp
//  BoE
//

#include "gfx/imgui_layer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"

#include "tools/prefs.hpp"

namespace boe {
namespace gfx {
namespace imgui_layer {
namespace {

bool g_ready = false;
int g_active_depth = 0;
bool g_pending = false;
SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
ImFont* g_font = nullptr;
ImFont* g_font_icon = nullptr;
float g_font_scale = 1.0f;

constexpr float BASE_SMALL = 13.0f;
constexpr float BASE_REGULAR = 16.0f;
constexpr float BASE_LARGE = 21.0f;

ImVec4 rgba(int r, int g, int b, int a = 255) {
	return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}

std::vector<std::string> candidate_fonts() {
	std::vector<std::string> out;
	if(const char* env = std::getenv("BOE_UI_FONT")) {
		if(*env) out.emplace_back(env);
	}
#if defined(__APPLE__)
	out.emplace_back("/System/Library/Fonts/SFNS.ttf");
	out.emplace_back("/System/Library/Fonts/HelveticaNeue.ttc");
	out.emplace_back("/System/Library/Fonts/Helvetica.ttc");
	out.emplace_back("/System/Library/Fonts/Supplemental/Arial.ttf");
#elif defined(_WIN32)
	out.emplace_back("C:/Windows/Fonts/segoeui.ttf");
	out.emplace_back("C:/Windows/Fonts/arial.ttf");
#else
	out.emplace_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
	out.emplace_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
	out.emplace_back("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf");
	out.emplace_back("/usr/share/fonts/truetype/inter/Inter-Regular.ttf");
#endif
	// The game ships a plain UI font; it is a last-resort fallback so the
	// dialogs still render if no system font is available.
	out.emplace_back("rsrc/fonts/plain.ttf");
	out.emplace_back("../rsrc/fonts/plain.ttf");
	return out;
}

bool file_exists(const std::string& path) {
	FILE* f = std::fopen(path.c_str(), "rb");
	if(!f) return false;
	std::fclose(f);
	return true;
}

void load_fonts() {
	ImGuiIO& io = ImGui::GetIO();
	io.Fonts->Clear();

	const float dpi = dpi_scale();
	// Fonts are rasterized at logical size; the backend raises the atlas
	// density to the window's pixel ratio automatically (ImGui 1.92+).
	ImFontConfig cfg;
	cfg.PixelSnapH = false;
	cfg.OversampleH = 2;
	cfg.OversampleV = 1;
	(void)dpi;

	g_font = nullptr;
	for(const std::string& path : candidate_fonts()) {
		if(!file_exists(path)) continue;
		g_font = io.Fonts->AddFontFromFileTTF(path.c_str(), BASE_REGULAR, &cfg);
		if(g_font) {
			if(std::getenv("BOE_DEBUG_IMGUI"))
				std::fprintf(stderr, "IMGUI font: %s\n", path.c_str());
			break;
		}
	}
	if(!g_font) {
		g_font = io.Fonts->AddFontDefaultVector();
		if(std::getenv("BOE_DEBUG_IMGUI"))
			std::fprintf(stderr, "IMGUI font: built-in fallback\n");
	}
	io.FontDefault = g_font;

	// Icons are drawn from the game's SVG action art, so no icon font is
	// needed. Keep the pointer for future use and clarity.
	g_font_icon = g_font;
}

float scaled(float base) {
	return std::round(base * g_font_scale);
}

} // namespace

bool init(SDL_Window* window, SDL_Renderer* renderer) {
	if(g_ready) return true;
	if(!window || !renderer) return false;

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr; // dialogs are placed by the game, not by imgui.ini
	io.LogFilename = nullptr;
	// Do not let ImGui consume Tab/arrow keys as focus navigation.  The game
	// already owns the keyboard, and keyboard nav otherwise steals focus in
	// dialogs and makes choices cycle without a mouse click.
	io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
	io.ConfigNavCursorVisibleAuto = true;
	io.ConfigNavEscapeClearFocusItem = true;
	io.ConfigWindowsMoveFromTitleBarOnly = true;

	// Accessibility: a user pref scales the whole UI text (and the metrics
	// that depend on it) without touching the legacy UIScale pref.
	g_font_scale = static_cast<float>(get_float_pref("UIFontScale", 1.0));
	if(const char* env = std::getenv("BOE_UI_SCALE")) {
		float v = std::strtof(env, nullptr);
		if(v >= 0.75f && v <= 3.0f) g_font_scale = v;
	}
	g_font_scale = std::clamp(g_font_scale, 0.75f, 3.0f);

	apply_theme();
	load_fonts();

	if(!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
		ImGui::DestroyContext();
		return false;
	}
	if(!ImGui_ImplSDLRenderer3_Init(renderer)) {
		ImGui_ImplSDL3_Shutdown();
		ImGui::DestroyContext();
		return false;
	}

	g_window = window;
	g_renderer = renderer;
	g_ready = true;
	g_active_depth = 0;
	g_pending = false;
	return true;
}

void shutdown() {
	if(!g_ready) return;
	ImGui_ImplSDLRenderer3_Shutdown();
	ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext();
	g_ready = false;
	g_active_depth = 0;
	g_pending = false;
	g_window = nullptr;
	g_renderer = nullptr;
	g_font = nullptr;
	g_font_icon = nullptr;
}

bool ready() {
	return g_ready;
}

SDL_Window* window() {
	return g_window;
}

SDL_Renderer* renderer() {
	return g_renderer;
}

void process_event(const SDL_Event& event) {
	if(!g_ready || !active()) return;
	// ImGui's SDL backend only updates the mouse position on motion events.
	// If a dialog opens under a stationary cursor, the first click arrives as
	// a button event with a stale (often off-screen) position and hits nothing.
	// Feed the position from the button event before the backend sees it.
	// Only do this for the window ImGui is attached to: button events from the
	// minimap (a separate OS window) must not move ImGui's cursor, or its
	// coordinates get interpreted in the main window and change hover/selection
	// behind the dialog.
	if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
		SDL_WindowID main_id = g_window ? SDL_GetWindowID(g_window) : 0;
		if(event.button.windowID == main_id) {
			ImGuiIO& io = ImGui::GetIO();
			io.AddMousePosEvent(static_cast<float>(event.button.x), static_cast<float>(event.button.y));
		}
	}
	if(event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
		|| event.type == SDL_EVENT_MOUSE_BUTTON_UP || event.type == SDL_EVENT_MOUSE_WHEEL
		|| event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP
		|| event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_WINDOW_FOCUS_GAINED
		|| event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
		ImGui_ImplSDL3_ProcessEvent(&event);
	}
}

void set_active(bool active) {
	if(!g_ready) return;
	if(active) {
		// A dialog/overlay can open from a mouse press.  If ImGui was
		// inactive for the press, its internal mouse state is stale; reset it,
		// then seed the real cursor position so the first click does not depend
		// on a motion event arriving first. Do this for nested dialogs too:
		// they must not inherit the parent's mouse-down state.
		ImGuiIO& io = ImGui::GetIO();
		io.ClearInputMouse();
		if(g_window) {
			float mx = 0, my = 0;
			int wx = 0, wy = 0;
			SDL_GetGlobalMouseState(&mx, &my);
			SDL_GetWindowPosition(g_window, &wx, &wy);
			io.AddMousePosEvent(mx - static_cast<float>(wx), my - static_cast<float>(wy));
		}
		g_active_depth++;
		return;
	}
	if(g_active_depth > 0) g_active_depth--;
	if(g_active_depth == 0) {
		// Drop stale input queued while the overlay was inactive. This must
		// clear the event queue too, not just the current key/mouse state:
		// the final event pump before closing the dialog can leave a click in
		// ImGui's queue, which would otherwise be applied to whatever dialog
		// opens next (random selections / clicks that never reach the player).
		discard_pending_input();
		g_pending = false;
	}
}

void discard_pending_input() {
	if(!g_ready) return;
	ImGuiIO& io = ImGui::GetIO();
	io.ClearEventsQueue();
	io.ClearInputKeys();
	io.ClearInputMouse();
}

bool active() {
	return g_ready && g_active_depth > 0;
}

void new_frame() {
	if(!g_ready || !active()) return;
	ImGui_ImplSDL3_NewFrame();
	ImGui_ImplSDLRenderer3_NewFrame();
	ImGui::NewFrame();
	if(std::getenv("BOE_DEBUG_IMGUI")) {
		static int n = 0;
		if(++n % 60 == 1) {
			ImGuiIO& io = ImGui::GetIO();
			std::fprintf(stderr, "IMGUI frame display=%.0fx%.0f fbscale=%.2fx%.2f\n",
				io.DisplaySize.x, io.DisplaySize.y, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
		}
	}
}

void end_frame() {
	if(!g_ready || !active()) return;
	ImGui::Render();
	g_pending = true;
}

bool has_pending_frame() {
	return g_ready && g_pending;
}

void render_pending(SDL_Renderer* renderer) {
	if(!g_ready || !g_pending || !renderer) return;
	ImDrawData* data = ImGui::GetDrawData();
	if(data) {
		// The game's design view leaves a user render scale on the SDL renderer.
		// ImGui's SDL3 backend expects the renderer scale to be the framebuffer
		// scale (it then scales clip rects by 1 and lets SDL scale vertices).
		// Leaving the game's design scale here would draw the dialog at HUD
		// design-unit scale instead of logical window units.
		ImGuiIO& io = ImGui::GetIO();
		float sx = io.DisplayFramebufferScale.x > 0.0f ? io.DisplayFramebufferScale.x : 1.0f;
		float sy = io.DisplayFramebufferScale.y > 0.0f ? io.DisplayFramebufferScale.y : 1.0f;
		SDL_SetRenderScale(renderer, sx, sy);
		SDL_SetRenderViewport(renderer, nullptr);
		SDL_SetRenderClipRect(renderer, nullptr);
		SDL_SetRenderTarget(renderer, nullptr);
		ImGui_ImplSDLRenderer3_RenderDrawData(data, renderer);
	}
	g_pending = false;
}

float dpi_scale() {
	if(!g_window) return 1.0f;
	float d = SDL_GetWindowPixelDensity(g_window);
	return d > 0.0f ? d : 1.0f;
}

float font_size_small() {
	return scaled(BASE_SMALL);
}

float font_size() {
	return scaled(BASE_REGULAR);
}

float font_size_large() {
	return scaled(BASE_LARGE);
}

float measure_text(const std::string& text, bool large) {
	if(!g_ready || !g_font || text.empty()) return 0.0f;
	const float size = large ? font_size_large() : font_size();
	return g_font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x;
}

float measure_wrapped_height(const std::string& text, float wrap_width, bool large) {
	if(!g_ready || !g_font || text.empty()) return 0.0f;
	const float size = large ? font_size_large() : font_size();
	return g_font->CalcTextSizeA(size, FLT_MAX, wrap_width, text.c_str()).y;
}

void reload_fonts() {
	if(!g_ready) return;
	load_fonts();
}

void apply_theme() {
	ImGuiStyle& style = ImGui::GetStyle();
	ImGui::StyleColorsDark();

	const float s = g_font_scale;
	const float r = 5.0f;

	style.WindowPadding = ImVec2(std::round(18 * s), std::round(14 * s));
	style.FramePadding = ImVec2(std::round(12 * s), std::round(7 * s));
	style.CellPadding = ImVec2(std::round(8 * s), std::round(5 * s));
	style.ItemSpacing = ImVec2(std::round(9 * s), std::round(8 * s));
	style.ItemInnerSpacing = ImVec2(std::round(7 * s), std::round(5 * s));
	style.IndentSpacing = std::round(18 * s);
	style.ScrollbarSize = std::round(14 * s);
	style.GrabMinSize = std::round(12 * s);
	style.WindowBorderSize = 1.0f;
	style.ChildBorderSize = 1.0f;
	style.PopupBorderSize = 1.0f;
	style.FrameBorderSize = 0.0f;
	style.WindowRounding = 10.0f;
	style.ChildRounding = 8.0f;
	style.FrameRounding = r;
	style.PopupRounding = 8.0f;
	style.ScrollbarRounding = 7.0f;
	style.GrabRounding = r;
	style.TabRounding = r;
	style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
	style.WindowMenuButtonPosition = ImGuiDir_None;
	style.WindowMinSize = ImVec2(std::round(280 * s), std::round(140 * s));
	style.FontSizeBase = font_size();
	style.SeparatorTextBorderSize = 1.0f;
	style.SeparatorTextAlign = ImVec2(0.0f, 0.5f);
	style.SeparatorTextPadding = ImVec2(0, std::round(6 * s));

	ImVec4* c = style.Colors;
	// Surfaces
	c[ImGuiCol_WindowBg] = rgba(22, 24, 31, 252);
	c[ImGuiCol_ChildBg] = rgba(15, 17, 23, 255);
	c[ImGuiCol_PopupBg] = rgba(28, 31, 40, 252);
	c[ImGuiCol_MenuBarBg] = rgba(26, 29, 37, 255);
	// Borders and separators
	c[ImGuiCol_Border] = rgba(72, 78, 94, 255);
	c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0);
	c[ImGuiCol_Separator] = rgba(52, 57, 70, 255);
	c[ImGuiCol_SeparatorHovered] = rgba(198, 152, 66, 220);
	c[ImGuiCol_SeparatorActive] = rgba(224, 178, 88, 255);
	// Text
	c[ImGuiCol_Text] = rgba(226, 229, 237, 255);
	c[ImGuiCol_TextDisabled] = rgba(128, 134, 150, 255);
	// Frames (inputs, combos)
	c[ImGuiCol_FrameBg] = rgba(34, 38, 48, 255);
	c[ImGuiCol_FrameBgHovered] = rgba(45, 50, 63, 255);
	c[ImGuiCol_FrameBgActive] = rgba(54, 60, 76, 255);
	// Title bar
	c[ImGuiCol_TitleBg] = rgba(28, 31, 40, 255);
	c[ImGuiCol_TitleBgActive] = rgba(34, 38, 48, 255);
	c[ImGuiCol_TitleBgCollapsed] = rgba(24, 26, 33, 220);
	// Buttons
	c[ImGuiCol_Button] = rgba(43, 48, 60, 255);
	c[ImGuiCol_ButtonHovered] = rgba(58, 65, 82, 255);
	c[ImGuiCol_ButtonActive] = rgba(72, 80, 100, 255);
	// Selection / headers
	c[ImGuiCol_Header] = rgba(49, 56, 72, 255);
	c[ImGuiCol_HeaderHovered] = rgba(41, 47, 60, 255);
	c[ImGuiCol_HeaderActive] = rgba(58, 66, 84, 255);
	// Accent
	c[ImGuiCol_CheckMark] = rgba(224, 178, 88, 255);
	c[ImGuiCol_SliderGrab] = rgba(198, 152, 66, 255);
	c[ImGuiCol_SliderGrabActive] = rgba(224, 178, 88, 255);
	c[ImGuiCol_NavCursor] = rgba(232, 186, 96, 255);
	c[ImGuiCol_NavWindowingHighlight] = rgba(232, 186, 96, 220);
	c[ImGuiCol_NavWindowingDimBg] = rgba(0, 0, 0, 120);
	c[ImGuiCol_ModalWindowDimBg] = rgba(0, 0, 0, 110);
	// Scrollbars
	c[ImGuiCol_ScrollbarBg] = rgba(15, 17, 23, 140);
	c[ImGuiCol_ScrollbarGrab] = rgba(78, 85, 102, 255);
	c[ImGuiCol_ScrollbarGrabHovered] = rgba(104, 112, 132, 255);
	c[ImGuiCol_ScrollbarGrabActive] = rgba(128, 137, 160, 255);
	// Tables
	c[ImGuiCol_TableHeaderBg] = rgba(30, 34, 43, 255);
	c[ImGuiCol_TableBorderStrong] = rgba(72, 78, 94, 255);
	c[ImGuiCol_TableBorderLight] = rgba(46, 51, 63, 255);
	c[ImGuiCol_TableRowBg] = rgba(0, 0, 0, 0);
	c[ImGuiCol_TableRowBgAlt] = rgba(255, 255, 255, 7);
	// Tabs
	c[ImGuiCol_Tab] = rgba(34, 38, 48, 255);
	c[ImGuiCol_TabHovered] = rgba(58, 65, 82, 255);
	c[ImGuiCol_TabSelected] = rgba(49, 56, 72, 255);
	c[ImGuiCol_TabDimmed] = rgba(28, 31, 40, 255);
	c[ImGuiCol_TabDimmedSelected] = rgba(43, 48, 60, 255);
	// Tooltips
	c[ImGuiCol_TextSelectedBg] = rgba(198, 152, 66, 90);
}

} // namespace imgui_layer
} // namespace gfx
} // namespace boe
