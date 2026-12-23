//
//  dialog_host.cpp
//  BoE
//
//  The per-window dialog host: each dialog gets its own OS window. This is the
//  behaviour the game has always had; the code here was lifted out of
//  cDialog::begin()/finish()/draw() unchanged, so a refactor to a composited
//  host has something known-good to compare against (test/visual_ab.sh).
//

#include "client/display.hpp"
#include "dialogxml/dialogs/dialog.hpp"
#include "dialogxml/dialogs/dialog_host.hpp"
#include "gfx/render_image.hpp"
#include "gfx/render_text.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <SDL3/SDL.h>

#include "tools/winutil.hpp"

namespace {
class cWindowDialogHost : public cDialogHost {
	ui::RenderWindow win;
	bool modal_pushed = false;
	std::unique_ptr<ModalSession> modal_session;

public:
	ui::RenderTarget& target() override { return win; }

	void open(ui::Vector2u size, ui::Vector2i position) override {
		// Sometimes it seems like the Cocoa menu handling clobbers the active
		// rendering context. For whatever reason, delaying 100 milliseconds
		// appears to fix this.
		ui::sleep(ui::milliseconds(100));
		// So this little section of code is a real-life valley of dying things.
		// Instantiating a window and then closing it seems to fix the update
		// error, because magic.
		win.create(ui::VideoMode(1, 1), "");
		win.close();
		win.create(ui::VideoMode(size.x, size.y), "Dialog", ui::Style::Titlebar);
		if(SDL_Window* modal = win.getSdlWindow()) {
			ui::priv::pushModal(modal);
			modal_pushed = true;
		}
		win.setPosition({position.x, position.y});
	}

	void close() override {
		win.close();
		modal_pushed = false;
		modal_session.reset();
	}

	void setVisible(bool visible) override { win.setVisible(visible); }

	ui::Vector2u getSize() const override { return win.getSize(); }
	ui::Vector2i getPosition() const override { return win.getPosition(); }

	void beginFrame() override { win.setActive(false); }

	void setDrawScale(float ui_scale) override {
		// Scale dialogs: controls are laid out in design units, so the view
		// viewport carries the UI scale.
		ui::View view = win.getDefaultView();
		view.setViewport(ui::FloatRect(0, 0, ui_scale, ui_scale));
		win.setView(view);
	}

	void endFrame() override {
		win.setActive();
		win.display();
	}

	bool pollEvent(ui::Event& event) override { return ::pollEvent(win, event); }
	ui::Vector2i getMousePosition() const override { return ui::Mouse::getPosition(win); }
	bool checkMoved(int& last_x, int& last_y) override { return check_window_moved(win, last_x, last_y); }

	void beginTextInput() override { win.startTextInput(); }
	void endTextInput() override { win.stopTextInput(); }

	void enterModal(const cDialogHost* parent) override {
		// This is a loose modal session, as it doesn't prevent you from clicking
		// away, but it does prevent editing other dialogs, and it also keeps
		// this window on top even when it loses focus.
		ui::Window* parent_win = parent ? parent->nativeWindow() : nullptr;
		modal_session = parent_win
			? std::make_unique<ModalSession>(win, *parent_win)
			: std::make_unique<ModalSession>(win, *display().native_window());
	}

	void leaveModal() override {
		modal_session.reset();
		if(modal_pushed) {
			ui::priv::popModal(win.getSdlWindow());
			modal_pushed = false;
		}
	}

	void discardForeignInput() override { ui::priv::discardInputEventsExcept(win.getSdlWindow()); }

	void raise() override { makeFrontWindow(win); }

	ui::RenderWindow* nativeWindow() const override { return const_cast<ui::RenderWindow*>(&win); }

	void debugDumpFrame(const std::string& tag) override;
};

void cWindowDialogHost::debugDumpFrame(const std::string& tag) {
	// Diagnostics: read back the dialog's own frame and report whether it
	// rendered as expected or came out black.
	win.setActive();
	SDL_Renderer* r = win.getRenderer();
	// Direct SDL probe: bypass the compat layer entirely.
	SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
	SDL_SetRenderDrawColor(r, 255, 0, 0, 255);
	SDL_FRect probe{10, 10, 20, 20};
	SDL_RenderFillRect(r, &probe);
	SDL_Rect vp{}; SDL_Rect clip{};
	SDL_GetRenderViewport(r, &vp);
	SDL_GetRenderClipRect(r, &clip);
	std::fprintf(stderr, "DLGSTATE viewport=(%d,%d,%d,%d) clip=(%d,%d,%d,%d) target=%s\n",
		vp.x, vp.y, vp.w, vp.h, clip.x, clip.y, clip.w, clip.h,
		SDL_GetRenderTarget(r) ? "RT" : "WIN");
	SDL_Surface* px = SDL_RenderReadPixels(r, nullptr);
	if(px) {
		const unsigned char* base = (const unsigned char*)px->pixels;
		auto sample = [&](int x, int y) {
			const unsigned char* row = base + y * px->pitch;
			return (row[x*4] << 16) | (row[x*4+1] << 8) | row[x*4+2];
		};
		std::fprintf(stderr, "DLGPIX win=%ux%u center=%06X tl=%06X br=%06X str='%s'\n",
			px->w, px->h, sample(px->w/2, px->h/2), sample(15,15), sample(px->w-3, px->h-3),
			tag.c_str());
		SDL_DestroySurface(px);
	}
}
} // namespace

// ---------------------------------------------------------------- composited

namespace {
bool g_composited = false;

/// Draws dialogs into the main game window instead of creating one OS window
/// per dialog. The main window's view is translated to the dialog's rect and
/// scaled by the UI scale, so the existing cDialog/widget drawing code works
/// unchanged. Input is polled from the main window and translated back.
class cCompositedDialogHost : public cDialogHost {
	static std::vector<cCompositedDialogHost*> open_hosts;
	static bool minimap_was_visible;

	ui::RenderTexture render_;
	ui::Texture background_;
	ui::Vector2u size_{0, 0};
	ui::Vector2i relative_pos_{0, 0}; // dialog top-left within the main window
	bool open_ = false;
	bool visible_ = true;
	bool window_closed_ = false;
	std::function<void()> redraw_;

	static ui::Vector2i main_window_position() {
		if(auto* win = display().native_window()) return win->getPosition();
		return {0, 0};
	}

	ui::Vector2i relative_position() const { return relative_pos_; }

	void capture_background() {
		auto* win = display().native_window();
		if(!win) return;
		SDL_Renderer* r = win->getRenderer();
		if(!r) return;
		SDL_SetRenderViewport(r, nullptr);
		SDL_SetRenderScale(r, 1.0f, 1.0f);
		SDL_SetRenderClipRect(r, nullptr);
		SDL_Surface* surf = SDL_RenderReadPixels(r, nullptr);
		if(!surf) return;
		ui::Image image;
		image.setSurface(surf);
		background_.update(image);
	}

	static void translate_mouse(ui::Event& event, ui::Vector2i offset) {
		switch(event.type) {
			case ui::Event::MouseMoved:
				event.mouseMove.x -= offset.x;
				event.mouseMove.y -= offset.y;
				break;
			case ui::Event::MouseButtonPressed:
			case ui::Event::MouseButtonReleased:
				event.mouseButton.x -= offset.x;
				event.mouseButton.y -= offset.y;
				break;
			case ui::Event::MouseWheelMoved:
				event.mouseWheel.x -= offset.x;
				event.mouseWheel.y -= offset.y;
				break;
			case ui::Event::MouseWheelScrolled:
				event.mouseWheelScroll.x -= offset.x;
				event.mouseWheelScroll.y -= offset.y;
				break;
			case ui::Event::TouchBegan:
			case ui::Event::TouchMoved:
			case ui::Event::TouchEnded:
				event.touch.x -= offset.x;
				event.touch.y -= offset.y;
				break;
			default:
				break;
		}
	}

	void detach_and_restore() {
		if(!open_) return;
		open_ = false;
		auto it = std::find(open_hosts.begin(), open_hosts.end(), this);
		if(it != open_hosts.end()) open_hosts.erase(it);
		// Put the game/editor frame back, then redraw whatever dialogs remain
		// underneath this one (bottom to top).
		if(cDialog::redraw_everything) cDialog::redraw_everything();
		for(cCompositedDialogHost* host : open_hosts)
			host->redraw();
		if(open_hosts.empty()) {
			display().minimap().set_floating(true);
			display().minimap().show(minimap_was_visible);
		}
	}

public:
	~cCompositedDialogHost() override {
		// Destructors must not redraw (the dialog's controls are already gone);
		// just remove the host from the z-order.
		if(open_) {
			auto it = std::find(open_hosts.begin(), open_hosts.end(), this);
			if(it != open_hosts.end()) open_hosts.erase(it);
			open_ = false;
		}
	}

	ui::RenderTarget& target() override { return render_; }

	void open(ui::Vector2u size, ui::Vector2i position) override {
		if(open_) detach_and_restore();
		size_ = size;
		ui::Vector2i main = main_window_position();
		relative_pos_ = {position.x - main.x, position.y - main.y};
		// Keep the dialog on-screen. A dialog can be slightly larger than the
		// main window (especially at UI scale 1.5); top-left is better than
		// clipping the title/controls at the top.
		ui::Vector2u main_size = display().target().getSize();
		int max_x = std::max(0, int(main_size.x) - int(size_.x));
		int max_y = std::max(0, int(main_size.y) - int(size_.y));
		relative_pos_.x = std::clamp(relative_pos_.x, 0, max_x);
		relative_pos_.y = std::clamp(relative_pos_.y, 0, max_y);
		render_.create(size.x, size.y);
		open_ = true;
		visible_ = true;
		window_closed_ = false;
		open_hosts.push_back(this);
		// The minimap is a separate OS window and would otherwise float above
		// the composited dialog and the main window. Demote it while a dialog is
		// open; the game's focus handling restores it afterwards.
		if(open_hosts.size() == 1) {
			minimap_was_visible = display().minimap().is_visible();
			display().minimap().show(false);
		}
		display().minimap().set_floating(false);
		display().raise_above_minimap();

		// Switching to a render texture invalidates the main window's backbuffer
		// on some backends (Metal), so the game HUD would only survive on
		// alternate frames. Redraw the game (and any parent dialogs) without
		// presenting, then capture that as this dialog's background. Every frame
		// restores the background before drawing the dialog, so the HUD is
		// stable instead of alternating.
		display().set_suppress_present(true);
		if(cDialog::redraw_everything) cDialog::redraw_everything();
		for(cCompositedDialogHost* host : open_hosts) {
			if(host != this) host->redraw();
		}
		display().set_suppress_present(false);
		capture_background();
	}

	void close() override { detach_and_restore(); }

	void setVisible(bool visible) override {
		visible_ = visible;
		if(!visible) detach_and_restore();
	}

	ui::Vector2u getSize() const override { return size_; }
	ui::Vector2i getPosition() const override {
		ui::Vector2i main = main_window_position();
		return {relative_pos_.x + main.x, relative_pos_.y + main.y};
	}

	void beginFrame() override {
		// Text drawn into a render texture is stored and composited later; it
		// must be cleared every frame or every previous frame's text is drawn
		// again on top (which reads as blinking/ghosting).
		clear_scale_aware_text(render_);
		render_.clearScissor();
		render_.setActive(true);
	}

	void setDrawScale(float ui_scale) override {
		// Scale design units to the render texture's device pixels. Keep the
		// viewport inside the texture: a viewport larger than the render texture
		// makes Metal's readback assert (the per-window host gets away with it
		// because a window clips).
		ui::View view;
		view.setSize(float(render_.getSize().x) / ui_scale, float(render_.getSize().y) / ui_scale);
		view.setViewport(ui::FloatRect{0, 0, 1, 1});
		render_.setView(view);
	}

	void endFrame() override {
		render_.display();
		ui::RenderTarget& main = display().target();
		auto* win = display().native_window();
		main.setActive(true);
		if(background_.getSize().x > 0) {
			// The captured background is in device pixels, so blit it through the
			// device view; the default view would scale it by the HiDPI ratio a
			// second time. The dialog itself is positioned in logical units.
			if(win) main.setView(win->getDeviceView());
			ui::Sprite bg(background_);
			bg.setPosition(0, 0);
			main.draw(bg);
		}
		main.setView(main.getDefaultView());
		draw_render_texture_at(render_, main, relative_pos_);
		display().present();
	}

	bool pollEvent(ui::Event& event) override {
		if(!display().poll_event(event)) return false;
		if(event.type == ui::Event::Closed) {
			window_closed_ = true;
			if(cDialog::onWindowClose) cDialog::onWindowClose();
			return false;
		}
		translate_mouse(event, relative_position());
		return true;
	}

	bool shouldClose() const override { return window_closed_; }

	ui::Vector2i getMousePosition() const override {
		if(auto* win = display().native_window()) {
			ui::Vector2i p = ui::Mouse::getPosition(*win);
			ui::Vector2i r = relative_position();
			return {p.x - r.x, p.y - r.y};
		}
		return {0, 0};
	}

	bool checkMoved(int&, int&) override { return false; }

	void beginTextInput() override {
		if(auto* win = display().native_window()) win->startTextInput();
	}
	void endTextInput() override {
		if(auto* win = display().native_window()) win->stopTextInput();
	}

	void enterModal(const cDialogHost* parent) override { (void)parent; }
	void leaveModal() override {}

	void discardForeignInput() override {
		if(auto* win = display().native_window())
			ui::priv::discardInputEventsExcept(win->getSdlWindow());
	}

	void raise() override {
		display().minimap().set_floating(false);
		display().raise_above_minimap();
	}

	ui::RenderWindow* nativeWindow() const override { return nullptr; }

	void setRedraw(std::function<void()> fn) override { redraw_ = std::move(fn); }
	void redraw() override { if(redraw_) redraw_(); }
};

std::vector<cCompositedDialogHost*> cCompositedDialogHost::open_hosts;
bool cCompositedDialogHost::minimap_was_visible = false;
} // namespace

std::unique_ptr<cDialogHost> make_dialog_host() {
	const char* override_host = std::getenv("BOE_DIALOG_HOST");
	if(override_host && std::string(override_host) == "window")
		return std::make_unique<cWindowDialogHost>();
	if(g_composited) return std::make_unique<cCompositedDialogHost>();
	return std::make_unique<cWindowDialogHost>();
}

void set_composited_dialogs(bool enabled) {
	g_composited = enabled;
}

bool composited_dialogs() {
	return g_composited;
}
