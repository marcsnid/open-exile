//
//  ui_events.cpp
//  BoE
//
//  Regression tests for the compat layer's SDL key mapping and per-window
//  event routing. Both bugs caused real, hard-to-diagnose input problems:
//  arrow/numpad keys were mapped to out-of-range enum values, and every
//  window's polling loop could consume events belonging to another window.
//

#include "catch.hpp"
#include "gfx/compat/ui.hpp"

namespace {

struct SdlVideoGuard {
	bool ok = false;
	SdlVideoGuard() { ok = SDL_Init(SDL_INIT_VIDEO); }
	~SdlVideoGuard() { if(ok) SDL_QuitSubSystem(SDL_INIT_VIDEO); }
};

void drain(ui::Window& win) {
	ui::Event ev;
	while(win.pollEvent(ev)) {}
}

struct ModalGuard {
	std::vector<SDL_Window*> pushed;
	void push(SDL_Window* window) {
		ui::priv::pushModal(window);
		pushed.push_back(window);
	}
	~ModalGuard() {
		for(auto it = pushed.rbegin(); it != pushed.rend(); ++it)
			ui::priv::popModal(*it);
	}
};

} // namespace

TEST_CASE("SDL keycodes map to the right compat keys") {
	using K = ui::Keyboard::Key;

	CHECK(ui::priv::keyFromSdl(SDLK_A) == K::A);
	CHECK(ui::priv::keyFromSdl(SDLK_Z) == K::Z);
	CHECK(ui::priv::keyFromSdl(SDLK_0) == K::Num0);
	CHECK(ui::priv::keyFromSdl(SDLK_9) == K::Num9);

	// Arrows used to fall into the F1..F15 numeric range and map to bogus
	// out-of-range values, so the game never recognised movement keys.
	CHECK(ui::priv::keyFromSdl(SDLK_LEFT) == K::Left);
	CHECK(ui::priv::keyFromSdl(SDLK_RIGHT) == K::Right);
	CHECK(ui::priv::keyFromSdl(SDLK_UP) == K::Up);
	CHECK(ui::priv::keyFromSdl(SDLK_DOWN) == K::Down);

	// Navigation keys share the same non-contiguous keycode range.
	CHECK(ui::priv::keyFromSdl(SDLK_INSERT) == K::Insert);
	CHECK(ui::priv::keyFromSdl(SDLK_HOME) == K::Home);
	CHECK(ui::priv::keyFromSdl(SDLK_PAGEUP) == K::PageUp);
	CHECK(ui::priv::keyFromSdl(SDLK_END) == K::End);
	CHECK(ui::priv::keyFromSdl(SDLK_PAGEDOWN) == K::PageDown);
	CHECK(ui::priv::keyFromSdl(SDLK_PAUSE) == K::Pause);

	// Numpad digit keycodes are not ordered (KP_0 > KP_9), so the old range
	// check matched nothing.
	CHECK(ui::priv::keyFromSdl(SDLK_KP_0) == K::Numpad0);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_1) == K::Numpad1);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_2) == K::Numpad2);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_3) == K::Numpad3);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_4) == K::Numpad4);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_5) == K::Numpad5);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_6) == K::Numpad6);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_7) == K::Numpad7);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_8) == K::Numpad8);
	CHECK(ui::priv::keyFromSdl(SDLK_KP_9) == K::Numpad9);

	// F13-F15 have keycodes far away from F1-F12 and must be explicit.
	CHECK(ui::priv::keyFromSdl(SDLK_F1) == K::F1);
	CHECK(ui::priv::keyFromSdl(SDLK_F12) == K::F12);
	CHECK(ui::priv::keyFromSdl(SDLK_F13) == K::F13);
	CHECK(ui::priv::keyFromSdl(SDLK_F14) == K::F14);
	CHECK(ui::priv::keyFromSdl(SDLK_F15) == K::F15);

	// Keys in the F1..F15 numeric gap must not be mistaken for function keys.
	CHECK(ui::priv::keyFromSdl(SDLK_PRINTSCREEN) == K::Unknown);
	CHECK(ui::priv::keyFromSdl(SDLK_SCROLLLOCK) == K::Unknown);
}

TEST_CASE("Window event routing delivers events only to their window") {
	SdlVideoGuard video;
	if(!video.ok) {
		WARN("SDL video unavailable; skipping window event routing test");
		return;
	}

	ui::Window a(ui::VideoMode(64, 64), "route-test-a", ui::Style::Hidden);
	ui::Window b(ui::VideoMode(64, 64), "route-test-b", ui::Style::Hidden);
	if(!a.getSdlWindow() || !b.getSdlWindow()) {
		WARN("SDL window creation unavailable; skipping window event routing test");
		return;
	}
	SDL_WindowID a_id = SDL_GetWindowID(a.getSdlWindow());
	SDL_WindowID b_id = SDL_GetWindowID(b.getSdlWindow());
	REQUIRE(a_id != b_id);

	drain(a);
	drain(b);

	SDL_Event raw{};
	raw.type = SDL_EVENT_KEY_DOWN;
	raw.key.windowID = a_id;
	raw.key.key = SDLK_UP;
	raw.key.down = true;
	REQUIRE(SDL_PushEvent(&raw));

	ui::Event ev;
	// Polling b first also pumps the global SDL queue, but it must only hand
	// back b's own events.
	CHECK_FALSE(b.pollEvent(ev));
	REQUIRE(a.pollEvent(ev));
	CHECK(ev.type == ui::Event::KeyPressed);
	CHECK(ev.key.code == ui::Keyboard::Up);
	CHECK_FALSE(a.pollEvent(ev));
}

TEST_CASE("Window event routing preserves mouse coordinates and targets") {
	SdlVideoGuard video;
	if(!video.ok) {
		WARN("SDL video unavailable; skipping window event routing test");
		return;
	}

	ui::Window a(ui::VideoMode(120, 90), "route-mouse-a", ui::Style::Hidden);
	ui::Window b(ui::VideoMode(120, 90), "route-mouse-b", ui::Style::Hidden);
	if(!a.getSdlWindow() || !b.getSdlWindow()) {
		WARN("SDL window creation unavailable; skipping window event routing test");
		return;
	}
	drain(a);
	drain(b);

	SDL_Event raw{};
	raw.type = SDL_EVENT_MOUSE_MOTION;
	raw.motion.windowID = SDL_GetWindowID(b.getSdlWindow());
	raw.motion.x = 33;
	raw.motion.y = 44;
	REQUIRE(SDL_PushEvent(&raw));

	ui::Event ev;
	CHECK_FALSE(a.pollEvent(ev));
	REQUIRE(b.pollEvent(ev));
	CHECK(ev.type == ui::Event::MouseMoved);
	CHECK(ev.mouseMove.x == 33);
	CHECK(ev.mouseMove.y == 44);
}

TEST_CASE("Modal input draining drops stale input but keeps focus events") {
	SdlVideoGuard video;
	if(!video.ok) {
		WARN("SDL video unavailable; skipping dialog input draining test");
		return;
	}

	ui::Window game(ui::VideoMode(120, 90), "drain-game", ui::Style::Hidden);
	ui::Window dialog(ui::VideoMode(120, 90), "drain-dialog", ui::Style::Hidden);
	if(!game.getSdlWindow() || !dialog.getSdlWindow()) {
		WARN("SDL window creation unavailable; skipping dialog input draining test");
		return;
	}
	SDL_WindowID game_id = SDL_GetWindowID(game.getSdlWindow());
	SDL_WindowID dialog_id = SDL_GetWindowID(dialog.getSdlWindow());
	drain(game);
	drain(dialog);

	SDL_Event key{};
	key.type = SDL_EVENT_KEY_DOWN;
	key.key.windowID = game_id;
	key.key.key = SDLK_LEFT;
	key.key.down = true;
	REQUIRE(SDL_PushEvent(&key));

	SDL_Event focus{};
	focus.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
	focus.window.windowID = game_id;
	REQUIRE(SDL_PushEvent(&focus));

	SDL_Event dialog_key{};
	dialog_key.type = SDL_EVENT_KEY_DOWN;
	dialog_key.key.windowID = dialog_id;
	dialog_key.key.key = SDLK_RETURN;
	dialog_key.key.down = true;
	REQUIRE(SDL_PushEvent(&dialog_key));

	// The dialog is modal: stale game input must be dropped, but focus events
	// (needed for the game to notice it regained focus later) must survive.
	ui::priv::discardInputEventsExcept(dialog.getSdlWindow());

	ui::Event ev;
	REQUIRE(game.pollEvent(ev));
	CHECK(ev.type == ui::Event::GainedFocus);
	CHECK_FALSE(game.pollEvent(ev));

	REQUIRE(dialog.pollEvent(ev));
	CHECK(ev.type == ui::Event::KeyPressed);
	CHECK(ev.key.code == ui::Keyboard::Enter);
	CHECK_FALSE(dialog.pollEvent(ev));
}


TEST_CASE("Modal stack retargets keyboard input to the top dialog") {
	SdlVideoGuard video;
	if(!video.ok) {
		WARN("SDL video unavailable; skipping modal stack test");
		return;
	}

	ui::Window game(ui::VideoMode(120, 90), "modal-game", ui::Style::Hidden);
	ui::Window dialog(ui::VideoMode(120, 90), "modal-dialog", ui::Style::Hidden);
	if(!game.getSdlWindow() || !dialog.getSdlWindow()) {
		WARN("SDL window creation unavailable; skipping modal stack test");
		return;
	}
	SDL_WindowID game_id = SDL_GetWindowID(game.getSdlWindow());
	SDL_WindowID dialog_id = SDL_GetWindowID(dialog.getSdlWindow());
	drain(game);
	drain(dialog);

	ModalGuard modals;
	modals.push(dialog.getSdlWindow());

	SDL_Event key{};
	key.type = SDL_EVENT_KEY_DOWN;
	key.key.windowID = game_id; // OS still thinks the game window has focus
	key.key.key = SDLK_UP;
	key.key.down = true;
	REQUIRE(SDL_PushEvent(&key));

	ui::Event ev;
	// The game window must not receive it; the modal dialog must.
	CHECK_FALSE(game.pollEvent(ev));
	REQUIRE(dialog.pollEvent(ev));
	CHECK(ev.type == ui::Event::KeyPressed);
	CHECK(ev.key.code == ui::Keyboard::Up);

	// Nested modals: the newest one wins.
	modals.push(game.getSdlWindow());
	SDL_Event nested{};
	nested.type = SDL_EVENT_KEY_DOWN;
	nested.key.windowID = dialog_id;
	nested.key.key = SDLK_DOWN;
	nested.key.down = true;
	REQUIRE(SDL_PushEvent(&nested));
	CHECK_FALSE(dialog.pollEvent(ev));
	REQUIRE(game.pollEvent(ev));
	CHECK(ev.type == ui::Event::KeyPressed);
	CHECK(ev.key.code == ui::Keyboard::Down);

	// Mouse events are not retargeted; they still belong to the window under
	// the pointer.
	SDL_Event motion{};
	motion.type = SDL_EVENT_MOUSE_MOTION;
	motion.motion.windowID = dialog_id;
	motion.motion.x = 7;
	motion.motion.y = 9;
	REQUIRE(SDL_PushEvent(&motion));
	CHECK_FALSE(game.pollEvent(ev));
	REQUIRE(dialog.pollEvent(ev));
	CHECK(ev.type == ui::Event::MouseMoved);
	CHECK(ev.mouseMove.x == 7);
	CHECK(ev.mouseMove.y == 9);
}
