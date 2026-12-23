//
//  display.cpp
//  BoE
//
//  The client's display controller: the one place that owns the game window,
//  its design-unit view and the minimap window.
//

#include "client/display.hpp"

#include <utility>

#include "fileio/resmgr/res_image.hpp"
#include "gfx/render_image.hpp"
#include "tools/prefs.hpp"
#include "tools/winutil.hpp"

namespace boe {
namespace client {

// --- cPanelWindow ---------------------------------------------------------

void cPanelWindow::create(ui::Vector2u size, std::string title, unsigned style, float with_scale) {
	if(win.isOpen()) win.close();
	scale = with_scale < 0.1f ? 1.0f : with_scale;
	uint_scale_w = size.x;
	uint_scale_h = size.y;
	win.create(ui::VideoMode(size.x, size.y), title, style);
	// Controls are laid out in design units; the viewport carries the scale.
	ui::View view;
	view.reset(ui::FloatRect(0, 0, static_cast<float>(size.x), static_cast<float>(size.y)));
	view.setViewport(ui::FloatRect(0, 0, scale, scale));
	win.setView(view);
}

void cPanelWindow::close() {
	win.close();
}

void cPanelWindow::show(bool visible) {
	this->visible = visible;
	win.setVisible(visible);
}

void cPanelWindow::set_position(ui::Vector2i position) {
	win.setPosition(position);
}

void cPanelWindow::set_floating(bool floating) {
	setWindowFloating(win, floating);
}

void cPanelWindow::begin_frame() {
	win.setActive(false);
}

void cPanelWindow::present() {
	win.setActive(true);
	win.display();
}

bool cPanelWindow::poll_event(ui::Event& event) {
	return pollEvent(win, event);
}

void cPanelWindow::raise() {
	makeFrontWindow(win);
}

bool cPanelWindow::check_moved(int& last_x, int& last_y, const std::string& position_pref) {
	return check_window_moved(win, last_x, last_y, position_pref);
}

// --- cDisplay -------------------------------------------------------------

cDisplay& cDisplay::get() {
	static cDisplay instance;
	return instance;
}

void cDisplay::create(ui::VideoMode mode, std::string title, unsigned style, const ui::ContextSettings& settings) {
	win.create(mode, title, style, settings);
}

void cDisplay::close() {
	win.close();
}

void cDisplay::set_position(ui::Vector2i position) {
	win.setPosition(position);
}

void cDisplay::set_size(ui::Vector2u size) {
	if(SDL_Window* handle = win.getSdlWindow())
		SDL_SetWindowSize(handle, static_cast<int>(size.x), static_cast<int>(size.y));
}

rectangle cDisplay::bounds() const {
	return rectangle(win);
}

void cDisplay::set_title(std::string title) {
	win.setTitle(title);
}

void cDisplay::set_icon(unsigned width, unsigned height, const unsigned char* pixels) {
	win.setIcon(width, height, pixels);
}

ui::WindowHandle cDisplay::native_handle() {
	return win.getSystemHandle();
}

void cDisplay::clear(ui::Color colour) {
	win.clear(colour);
}

void cDisplay::begin_frame() {
	win.setActive(false);
}

void cDisplay::present() {
	if(suppress_present) return;
	win.display();
}

void cDisplay::use_native_view() {
	// Only the view changes. Do not touch the render target here: setActive()
	// also re-applies any stored clip rect, which is not what callers of this
	// expect (and left part of the startup screen unpainted).
	win.setView(win.getDefaultView());
}

void cDisplay::use_design_view() {
	win.setView(design_view);
}

void cDisplay::set_design_view(ui::Vector2u canvas_size, ui::FloatRect viewport) {
	design_view.reset(ui::FloatRect(0, 0, static_cast<float>(canvas_size.x), static_cast<float>(canvas_size.y)));
	design_view.setCenter(static_cast<float>(canvas_size.x) / 2, static_cast<float>(canvas_size.y) / 2);
	design_view.setViewport(viewport);
	// Deliberately do not apply it here: the window keeps its default view until
	// something asks for design units, which is what the code did before this
	// controller existed. Applying it at creation changed how the startup screen
	// was laid out, because the first startup frames are drawn before the first
	// redraw_screen() sets the view.
}

ui::Vector2i cDisplay::to_design_units(ui::Vector2i point) const {
	auto mapped = win.mapPixelToCoords(point, design_view);
	return {static_cast<int>(mapped.x), static_cast<int>(mapped.y)};
}

location cDisplay::to_design_units(location point) const {
	auto mapped = to_design_units(ui::Vector2i(point.x, point.y));
	return location(mapped.x, mapped.y);
}

ui::Vector2i cDisplay::to_window_units(ui::Vector2i point) const {
	// The design view maps view coords onto the viewport sub-rect of the
	// window: window_px = viewport.origin * window + view_unit * px_per_unit.
	auto vp = design_view.getViewport();
	auto sz = design_view.getSize();
	float sx = vp.width * win.getSize().x / sz.x;
	float sy = vp.height * win.getSize().y / sz.y;
	return {static_cast<int>(vp.left * win.getSize().x + point.x * sx),
			static_cast<int>(vp.top * win.getSize().y + point.y * sy)};
}

location cDisplay::to_window_units(location point) const {
	auto mapped = to_window_units(ui::Vector2i(point.x, point.y));
	return location(mapped.x, mapped.y);
}

void cDisplay::raise() {
	makeFrontWindow(win);
}

void cDisplay::raise_above_minimap() {
	makeFrontWindow(win, mini_map_window.native_window());
}

bool cDisplay::check_moved(int& last_x, int& last_y, const std::string& position_pref) {
	return check_window_moved(win, last_x, last_y, position_pref);
}

ui::Vector2i cDisplay::mouse_position() const {
	return ui::Mouse::getPosition(win);
}

bool cDisplay::poll_event(ui::Event& event) {
	return pollEvent(win, event);
}

void cDisplay::set_key_repeat(bool enabled) {
	win.setKeyRepeatEnabled(enabled);
}

void cDisplay::create_minimap(float scale) {
	if(scale < 0.1f) scale = 1.0f;
	unsigned w = static_cast<unsigned>(scale * 296);
	unsigned h = static_cast<unsigned>(scale * 277);
	mini_map_window.create({w, h}, "Map", ui::Style::Titlebar | ui::Style::Close, scale);
	// TODO why is 52,62 the default position, anyway?
	int map_x = get_int_pref("MapWindowX", 52);
	int map_y = get_int_pref("MapWindowY", 62);
	mini_map_window.set_position({map_x, map_y});
	mini_map_window.show(false);
	mini_map_window.set_floating(true);
	makeFrontWindow(win, mini_map_window.native_window());
}

} // namespace client
} // namespace boe

void debug_show_texture(const ui::Texture& texture, float seconds, std::string label) {
	ui::RenderWindow debug_window;
	debug_window.create(ui::VideoMode(texture.getSize().x, texture.getSize().y, 32), label);
	debug_window.setVisible(true);
	makeFrontWindow(debug_window);
	rect_draw_some_item(texture, rectangle(texture), debug_window, rectangle(texture));
	debug_window.display();
	ui::sleep(ui::seconds(seconds));
	debug_window.setVisible(false);
}

// The canvas surface. One definition for every binary: the game, the character
// editor and the scenario editor each get their own process-wide instance.
ui::RenderTarget& mainPtr() {
	return boe::client::cDisplay::get().target();
}

ui::RenderTarget& mini_map() {
	return boe::client::cDisplay::get().minimap().target();
}
