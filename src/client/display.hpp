//
//  display.hpp
//  BoE
//
//  The client's display controller.
//
//  This is the only place in the game, character editor or scenario editor that
//  owns a window, the design-unit view, or the minimap. Everything else asks
//  for what it wants in game terms ("present the frame", "draw 1:1 for a
//  moment", "where is this point on the canvas") and never sees a
//  ui::RenderWindow.
//
//  Keeping this boundary means the display model can change - one window with
//  dialogs composited inside it, HiDPI, a different backend - without game code
//  changing at all.
//

#ifndef BOE_CLIENT_DISPLAY_HPP
#define BOE_CLIENT_DISPLAY_HPP

#include <string>

#include <ui/Graphics.hpp>
#include <ui/System.hpp>
#include <ui/Window.hpp>

#include "location.hpp"

namespace boe {
namespace client {

/// A secondary window owned by the client. Today that is the automap/minimap.
class cPanelWindow {
	ui::RenderWindow win;
	float scale = 1.0f;
	unsigned uint_scale_w = 0, uint_scale_h = 0;
	bool visible = false;

public:
	ui::RenderTarget& target() { return win; }
	/// The OS window, for the controller and platform code only.
	ui::RenderWindow& native_window() { return win; }
	/// Create the window at `size`, drawn in design units scaled by `scale`.
	void create(ui::Vector2u size, std::string title, unsigned style, float scale);
	void close();
	bool is_open() const { return win.isOpen(); }
	bool is_visible() const { return visible; }
	void show(bool visible);
	void set_position(ui::Vector2i position);
	void set_floating(bool floating);
	/// Target this window for drawing, leaving the view alone.
	void begin_frame();
	/// Put what was drawn on screen.
	void present();
	bool poll_event(ui::Event& event);
	/// Bring this window to the front.
	void raise();
	/// True if the window moved since `last_x`/`last_y` were set; updates them.
	bool check_moved(int& last_x, int& last_y, const std::string& position_pref = "");
};

/// The game canvas: its window, its design-unit view and its minimap.
class cDisplay {
	ui::RenderWindow win;
	ui::View design_view;
	cPanelWindow mini_map_window;
	bool suppress_present = false;

public:
	static cDisplay& get();

	// --- Window lifecycle -------------------------------------------------
	void create(ui::VideoMode mode, std::string title, unsigned style,
		const ui::ContextSettings& settings = ui::ContextSettings());
	void close();
	bool is_open() const { return win.isOpen(); }
	void set_position(ui::Vector2i position);
	ui::Vector2u size() const { return win.getSize(); }
	void set_size(ui::Vector2u size);
	rectangle bounds() const;
	void set_title(std::string title);
	void set_icon(unsigned width, unsigned height, const unsigned char* pixels);
	/// The OS window handle, for platform code (menus) only. May be null.
	ui::WindowHandle native_handle();

	// --- Drawing ----------------------------------------------------------
	/// The surface the canvas is drawn on, in design units.
	ui::RenderTarget& target() { return win; }
	void clear(ui::Color colour);
	/// Target the canvas for drawing, leaving the current view alone.
	void begin_frame();
	/// Put what was drawn on screen.
	void present();
	/// Suppress the next present(s). Used while compositing a dialog: the game
	/// frame is redrawn without presenting, captured, and presented once with
	/// the dialog on top.
	void set_suppress_present(bool suppress) { suppress_present = suppress; }
	/// Draw 1:1 with the window's pixels, ignoring the UI scale (background
	/// blits and anything positioned in device units). Pair with use_design_view().
	void use_native_view();
	/// Draw in design units again, scaled by the UI scale.
	void use_design_view();
	/// Bring the canvas to the front, keeping keyboard focus.
	void raise();
	/// Bring the canvas to the front, above the minimap.
	void raise_above_minimap();
	/// True if the window moved since `last_x`/`last_y` were set; updates them.
	bool check_moved(int& last_x, int& last_y, const std::string& position_pref = "");
	/// The OS window, for platform code only (see native_handle()).
	ui::RenderWindow* native_window() { return &win; }
	/// Configure the design-unit view: a canvas of `canvas_size` units at `scale`.
	void set_design_view(ui::Vector2u canvas_size, ui::FloatRect viewport);
	const ui::View& get_design_view() const { return design_view; }
	/// Convert a window position to design (canvas) coordinates.
	ui::Vector2i to_design_units(ui::Vector2i point) const;
	location to_design_units(location point) const;
	/// Convert design (canvas) coordinates back to window units. The inverse
	/// of to_design_units.
	ui::Vector2i to_window_units(ui::Vector2i point) const;
	location to_window_units(location point) const;
	/// Current pointer position, in window units.
	ui::Vector2i mouse_position() const;

	// --- Input ------------------------------------------------------------
	bool poll_event(ui::Event& event);
	void set_key_repeat(bool enabled);

	// --- Minimap ----------------------------------------------------------
	cPanelWindow& minimap() { return mini_map_window; }
	/// Create the minimap window at `scale`, positioned from the saved prefs.
	void create_minimap(float scale);
};

} // namespace client
} // namespace boe

/// Debug helper: show a texture in its own window for the given time. Lives
/// here because it creates a window; game code should not.
void debug_show_texture(const ui::Texture& texture, float seconds = 2, std::string label = "");

/// The surface the game canvas is drawn on. Kept as a free function because
/// draw helpers take it directly; it is the same object as
/// cDisplay::get().target().
ui::RenderTarget& mainPtr();

/// The minimap's drawing surface (empty if the minimap was never created).
ui::RenderTarget& mini_map();

/// The client's display controller.
inline boe::client::cDisplay& display() {
	return boe::client::cDisplay::get();
}

#endif
