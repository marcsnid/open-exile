//
//  imgui_layer.hpp
//  BoE
//
//  Dear ImGui integration for the game window.
//
//  The game draws through the SDL3/SDL_Renderer compatibility layer. ImGui is
//  rendered as a final overlay on top of that frame, in window logical units,
//  with the renderer's HiDPI scale handled by the ImGui SDL3 backend.
//
//  The layer owns the ImGui context, the fonts and the theme. It is not a
//  second event loop: the one SDL event pump in gfx/compat/ui.cpp forwards
//  every event here, and Window::display() asks for the pending draw data.
//

#ifndef BOE_GFX_IMGUI_LAYER_HPP
#define BOE_GFX_IMGUI_LAYER_HPP

#include <string>

struct SDL_Window;
struct SDL_Renderer;
union SDL_Event;
struct ImFont;

namespace boe {
namespace gfx {
namespace imgui_layer {

/// Create the ImGui context and backends for a window/renderer pair.
/// Safe to call more than once; the first call wins.
bool init(SDL_Window* window, SDL_Renderer* renderer);
void shutdown();
bool ready();

/// The window/renderer the overlay is attached to.
SDL_Window* window();
SDL_Renderer* renderer();

/// Forward a raw SDL event to ImGui. Only events for the main window are
/// relevant; the layer filters them itself.
void process_event(const SDL_Event& event);

/// A dialog is open: events are forwarded and frames may be built.
void set_active(bool active);
bool active();

/// Drop any input ImGui has queued but not processed yet, along with its
/// current mouse/key state. Call this when a modal opens or closes so a click
/// that belonged to the previous window/dialog cannot activate a widget in the
/// next one. (ClearInputMouse/Keys alone do not clear the event queue.)
void discard_pending_input();

/// Build one ImGui frame. Call new_frame(), issue widgets, end_frame().
void new_frame();
void end_frame();

/// True when end_frame() produced draw data that has not been presented yet.
bool has_pending_frame();
/// Render and clear the pending draw data. Called by Window::display().
void render_pending(SDL_Renderer* renderer);

/// Window pixel density (2.0 on Retina, 1.0 otherwise).
float dpi_scale();

/// Logical font sizes, already including the user's UI font scale pref.
float font_size_small();
float font_size();
float font_size_large();

/// Measure a single line of text in logical units.
float measure_text(const std::string& text, bool large = false);
/// Height of wrapped text at the given width.
float measure_wrapped_height(const std::string& text, float wrap_width, bool large = false);

/// Load fonts from the given file (or the platform default when empty) and
/// rebuild the atlas. Exposed for the accessibility font-scale pref.
void reload_fonts();

/// Apply the modern dark theme to the current style.
void apply_theme();

} // namespace imgui_layer
} // namespace gfx
} // namespace boe

#endif
