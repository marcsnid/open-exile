//
//  smoke.cpp
//  BoE — SDL3 backend smoke test
//
//  A tiny standalone program that proves the SDL3 window/renderer path works
//  without involving the game. Build it separately; it is not linked into the
//  game binary.
//
//  Usage:
//    sdl3_smoke            # run interactively; close the window or press Esc
//    sdl3_smoke --auto     # render for ~2 seconds and exit (CI/headless)
//
//  On Linux, try:
//    SDL_VIDEODRIVER=wayland sdl3_smoke --auto
//

#define SDL_MAIN_HANDLED
#include "gfx/backend/sdl3/sdl3_window.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>

using boe::gfx::BlendMode;
using boe::gfx::Color;
using boe::gfx::InputEvent;
using boe::gfx::InputType;
using boe::gfx::Rect;

int main(int argc, char** argv) {
	bool auto_exit = false;
	for(int i = 1; i < argc; ++i) {
		if(std::strcmp(argv[i], "--auto") == 0) auto_exit = true;
	}

	try {
		boe::gfx::sdl3::Window win("BoE SDL3 Backend Smoke", 800, 600);
		std::printf("video_driver: %s\n", win.video_driver());
		std::printf("renderer: %s\n", win.renderer_name());

		auto& r = win.renderer();
		auto& t = win.target();

		// Optional asset checks. These are skipped gracefully if the smoke test
		// is run outside the repository root.
		auto font = r.load_font("rsrc/fonts/plain.ttf", 18);
		auto texture = r.load_texture("rsrc/graphics/buttons.png");
		if(!font) std::printf("ASSET_WARNING: rsrc/fonts/plain.ttf not found\n");
		if(!texture) std::printf("ASSET_WARNING: rsrc/graphics/buttons.png not found\n");
		if(texture) std::printf("texture: %dx%d\n", texture->width(), texture->height());
		if(font) {
			auto m = r.measure_text(*font, "Blades of Exile - SDL3/Metal");
			std::printf("text: %dx%d, font_height: %d\n", m.width, m.height, font->height());
		}
		auto offscreen = r.create_render_target(320, 200);
		if(offscreen) std::printf("offscreen: %dx%d\n", offscreen->width(), offscreen->height());
		else std::printf("ASSET_WARNING: offscreen render target failed\n");
		std::fflush(stdout);

		Uint64 start = SDL_GetTicks();
		bool running = true;
		while(running) {
			InputEvent ev;
			while(win.poll_event(ev)) {
				if(ev.type == InputType::Quit) running = false;
				if(ev.type == InputType::KeyDown && ev.key == SDLK_ESCAPE) running = false;
			}

			// Render an offscreen layer first, then composite it onto the window.
			if(offscreen) {
				r.begin_target(*offscreen);
				r.clear(*offscreen, Color{28, 36, 52, 255});
				r.fill_rect(*offscreen, Rect{8, 8, 312, 192}, Color{50, 70, 110, 255});
				r.frame_rect(*offscreen, Rect{8, 8, 312, 192}, Color{160, 200, 255, 255});
				r.fill_circle(*offscreen, Rect{24, 28, 120, 124}, Color{220, 120, 80, 255});
				if(font) r.draw_text(*offscreen, *font, "Offscreen layer", 24, 150, Color{255, 240, 200, 255});
				r.end_target();
			}

			r.begin_target(t);
			r.clear(t, Color{18, 18, 24, 255});

			// A few primitives that exercise the backend surface.
			r.fill_rect(t, Rect{40, 40, 340, 200}, Color{70, 130, 210, 255});
			r.frame_rect(t, Rect{40, 40, 340, 200}, Color{210, 225, 255, 255});
			r.fill_roundrect(t, Rect{390, 40, 760, 200}, 24, Color{50, 160, 120, 255});
			r.frame_roundrect(t, Rect{390, 40, 760, 200}, 24, Color{200, 255, 220, 255});
			r.fill_circle(t, Rect{80, 260, 280, 460}, Color{200, 90, 140, 255});
			r.frame_circle(t, Rect{80, 260, 280, 460}, Color{255, 220, 240, 255});

			// Thick line + moving marker.
			r.draw_line(t, 320, 300, 720, 520, 4, Color{240, 180, 80, 255}, BlendMode::Alpha);
			int x = 360 + static_cast<int>((SDL_GetTicks() - start) / 8) % 360;
			r.fill_rect(t, Rect{x, 250, x + 40, 290}, Color{255, 255, 255, 200});

			// Texture + text.
			if(texture) {
				int sw = std::min(160, texture->width());
				int sh = std::min(40, texture->height());
				r.draw_texture(t, *texture, Rect{0, 0, sw, sh},
					Rect{40, 500, 40 + sw * 2, 500 + sh * 2}, BlendMode::Alpha);
			}
			if(font) {
				r.draw_text(t, *font, "Blades of Exile - SDL3/Metal", 40, 545, Color{255, 255, 255, 255});
				r.draw_text(t, *font, "Wayland/Vulkan target; Metal on macOS", 40, 568, Color{180, 220, 255, 255});
			}
			if(offscreen) {
				r.draw_render_target(t, *offscreen, Rect{0, 0, offscreen->width(), offscreen->height()},
					Rect{440, 300, 760, 520}, BlendMode::Alpha);
			}

			r.present(t);
			win.delay(16);

			if(auto_exit && SDL_GetTicks() - start > 2000) running = false;
		}

		std::printf("SMOKE_OK\n");
		return 0;
	} catch(const std::exception& e) {
		std::fprintf(stderr, "SMOKE_FAIL: %s\n", e.what());
		return 1;
	}
}
