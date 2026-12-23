//
//  sdl3_window.hpp
//  BoE — SDL3 window and input backend
//

#ifndef BOE_GFX_BACKEND_SDL3_WINDOW_HPP
#define BOE_GFX_BACKEND_SDL3_WINDOW_HPP

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>

#include <cstdint>
#include <memory>

#include "gfx/backend/types.hpp"
#include "gfx/backend/renderer.hpp"

namespace boe {
namespace gfx {
namespace sdl3 {

class Window {
public:
	Window(const char* title, int width, int height);
	~Window();

	Window(const Window&) = delete;
	Window& operator=(const Window&) = delete;

	// Returns false when the event queue is empty.
	bool poll_event(InputEvent& out);

	void present();
	void delay(uint32_t ms);

	int width() const;
	int height() const;
	const char* video_driver() const;
	const char* renderer_name() const;

	IRenderer& renderer();
	RenderTarget& target();

private:
	SDL_Window* window_ = nullptr;
	SDL_Renderer* renderer_ = nullptr;
	std::unique_ptr<IRenderer> renderer_impl_;
	std::unique_ptr<RenderTarget> target_;
};

} // namespace sdl3
} // namespace gfx
} // namespace boe

#endif
