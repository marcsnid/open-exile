//
//  sdl3_window.cpp
//  BoE — SDL3 window, input, and 2D renderer backend
//

#define SDL_MAIN_HANDLED
#include "gfx/backend/sdl3/sdl3_window.hpp"

#include <SDL3_image/SDL_image.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace boe {
namespace gfx {
namespace sdl3 {

namespace {

SDL_FRect to_frect(Rect r) {
	return SDL_FRect{
		static_cast<float>(r.left),
		static_cast<float>(r.top),
		static_cast<float>(r.width()),
		static_cast<float>(r.height()),
	};
}

SDL_Color to_sdl_color(Color c) {
	return SDL_Color{c.r, c.g, c.b, c.a};
}

SDL_BlendMode to_sdl_blend(BlendMode mode) {
	switch(mode) {
		case BlendMode::None: return SDL_BLENDMODE_NONE;
		case BlendMode::Alpha: return SDL_BLENDMODE_BLEND;
		case BlendMode::Add: return SDL_BLENDMODE_ADD;
		case BlendMode::Multiply: return SDL_BLENDMODE_MUL;
	}
	return SDL_BLENDMODE_NONE;
}

SDL_FColor to_fcolor(Color c) {
	return SDL_FColor{
		c.r / 255.0f,
		c.g / 255.0f,
		c.b / 255.0f,
		c.a / 255.0f,
	};
}

// A texture handle owned by the SDL3 backend.
class Sdl3Texture : public Texture {
public:
	Sdl3Texture(SDL_Texture* tex, int width, int height)
		: texture(tex), w(width), h(height) {}
	~Sdl3Texture() override {
		if(texture) SDL_DestroyTexture(texture);
	}
	int width() const override { return w; }
	int height() const override { return h; }
	SDL_Texture* texture = nullptr;
private:
	int w = 0, h = 0;
};

class Sdl3Font : public Font {
public:
	explicit Sdl3Font(TTF_Font* f) : font(f), h(f ? TTF_GetFontHeight(f) : 0) {}
	~Sdl3Font() override {
		if(std::getenv("BOE_SDL3_STATS"))
			std::printf("text_cache: %zu hits, %zu misses, %zu entries\n", cache_hits, cache_misses, cache.size());
		cache.clear();
		if(font) TTF_CloseFont(font);
	}
	int height() const override { return h; }

	struct CachedText {
		SDL_Texture* texture = nullptr;
		int w = 0, h = 0;
		~CachedText() {
			if(texture) SDL_DestroyTexture(texture);
		}
	};

	CachedText* get_cached_text(SDL_Renderer* renderer, const std::string& text, Color colour) const {
		std::string key = cache_key(text, colour);
		auto it = cache.find(key);
		if(it != cache.end()) {
			++cache_hits;
			lru.remove(key);
			lru.push_front(key);
			return it->second.get();
		}

		++cache_misses;
		SDL_Color fg = SDL_Color{colour.r, colour.g, colour.b, colour.a};
		SDL_Surface* surface = TTF_RenderText_Blended(font, text.c_str(), text.size(), fg);
		if(!surface) return nullptr;
		SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surface);
		if(!tex) {
			SDL_DestroySurface(surface);
			return nullptr;
		}
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
		auto cached = std::make_shared<CachedText>();
		cached->texture = tex;
		cached->w = surface->w;
		cached->h = surface->h;
		SDL_DestroySurface(surface);

		if(cache.size() >= max_cache && !lru.empty()) {
			cache.erase(lru.back());
			lru.pop_back();
		}
		cache[key] = cached;
		lru.push_front(key);
		return cached.get();
	}

	TTF_Font* font = nullptr;
private:
	int h = 0;
	mutable size_t cache_hits = 0, cache_misses = 0;
	static constexpr size_t max_cache = 512;
	mutable std::unordered_map<std::string, std::shared_ptr<CachedText>> cache;
	mutable std::list<std::string> lru;

	static std::string cache_key(const std::string& text, Color c) {
		std::string key = text;
		key.push_back('\0');
		key.push_back(static_cast<char>(c.r));
		key.push_back(static_cast<char>(c.g));
		key.push_back(static_cast<char>(c.b));
		key.push_back(static_cast<char>(c.a));
		return key;
	}
};

class Sdl3RenderTarget : public RenderTarget {
public:
	Sdl3RenderTarget(SDL_Renderer* renderer, SDL_Texture* texture, int width, int height, bool owns)
		: renderer(renderer), texture(texture), w(width), h(height), owns_texture(owns) {}
	~Sdl3RenderTarget() override {
		if(owns_texture && texture) SDL_DestroyTexture(texture);
	}
	int width() const override { return w; }
	int height() const override { return h; }
	void update_size(int width, int height) { w = width; h = height; }
	SDL_Renderer* renderer = nullptr;
	SDL_Texture* texture = nullptr;
	int w = 0, h = 0;
	bool owns_texture = false;
	std::vector<SDL_Rect> clip_stack;
};

class Sdl3Renderer : public IRenderer {
public:
	explicit Sdl3Renderer(SDL_Renderer* renderer) : renderer(renderer) {}

	void clear(RenderTarget& target, Color colour) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawColor(rt.renderer, colour.r, colour.g, colour.b, colour.a);
		SDL_SetRenderDrawBlendMode(rt.renderer, SDL_BLENDMODE_NONE);
		SDL_RenderClear(rt.renderer);
	}

	void fill_rect(RenderTarget& target, Rect rect, Color colour) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawBlendMode(rt.renderer, SDL_BLENDMODE_BLEND);
		SDL_SetRenderDrawColor(rt.renderer, colour.r, colour.g, colour.b, colour.a);
		SDL_FRect r = to_frect(rect);
		SDL_RenderFillRect(rt.renderer, &r);
	}

	void frame_rect(RenderTarget& target, Rect rect, Color colour) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawBlendMode(rt.renderer, SDL_BLENDMODE_BLEND);
		SDL_SetRenderDrawColor(rt.renderer, colour.r, colour.g, colour.b, colour.a);
		SDL_FRect r = to_frect(rect);
		SDL_RenderRect(rt.renderer, &r);
	}

	void fill_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) override {
		fill_polygon(target, round_rect_points(rect, radius), colour);
	}

	void frame_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) override {
		frame_polygon(target, round_rect_points(rect, radius), colour);
	}

	void fill_circle(RenderTarget& target, Rect rect, Color colour) override {
		fill_polygon(target, ellipse_points(rect), colour);
	}

	void frame_circle(RenderTarget& target, Rect rect, Color colour) override {
		frame_polygon(target, ellipse_points(rect), colour);
	}

	void draw_line(RenderTarget& target, int x1, int y1, int x2, int y2,
		int thickness, Color colour, BlendMode mode) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawBlendMode(rt.renderer, to_sdl_blend(mode));
		SDL_SetRenderDrawColor(rt.renderer, colour.r, colour.g, colour.b, colour.a);
		float dx = static_cast<float>(x2 - x1);
		float dy = static_cast<float>(y2 - y1);
		float len = std::sqrt(dx * dx + dy * dy);
		if(len <= 0.0f || thickness <= 1) {
			SDL_RenderLine(rt.renderer, static_cast<float>(x1), static_cast<float>(y1),
				static_cast<float>(x2), static_cast<float>(y2));
			return;
		}
		// Build a quad for a thick line.
		float nx = -dy / len * (thickness / 2.0f);
		float ny = dx / len * (thickness / 2.0f);
		std::vector<SDL_Vertex> verts;
		verts.reserve(4);
		SDL_FColor fc = to_fcolor(colour);
		auto add = [&](float x, float y) {
			verts.push_back(SDL_Vertex{SDL_FPoint{x, y}, fc, SDL_FPoint{0.0f, 0.0f}});
		};
		add(x1 + nx, y1 + ny);
		add(x2 + nx, y2 + ny);
		add(x2 - nx, y2 - ny);
		add(x1 - nx, y1 - ny);
		const int indices[6] = {0, 1, 2, 0, 2, 3};
		SDL_RenderGeometry(rt.renderer, nullptr, verts.data(),
			static_cast<int>(verts.size()), indices, 6);
	}

	void draw_texture(RenderTarget& target, const Texture& texture,
		Rect source, Rect dest, BlendMode mode, Color tint) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		auto* tex = dynamic_cast<const Sdl3Texture*>(&texture);
		if(!tex || !tex->texture) return;
		SDL_SetRenderDrawBlendMode(rt.renderer, to_sdl_blend(mode));
		SDL_SetTextureColorMod(tex->texture, tint.r, tint.g, tint.b);
		SDL_SetTextureAlphaMod(tex->texture, tint.a);
		SDL_FRect src = to_frect(source);
		SDL_FRect dst = to_frect(dest);
		SDL_RenderTexture(rt.renderer, tex->texture, &src, &dst);
		SDL_SetTextureColorMod(tex->texture, 255, 255, 255);
		SDL_SetTextureAlphaMod(tex->texture, 255);
	}

	// The standalone backend has no mask shader equivalent yet; draw the
	// texture unmasked (only used by the smoke test).
	void draw_masked_texture(RenderTarget& target, const Texture& texture,
		Rect source, const Texture& mask, Rect dest, Color tint) override {
		(void)mask;
		draw_texture(target, texture, source, dest, BlendMode::None, tint);
	}

	std::unique_ptr<Texture> load_texture(const std::string& path) override {
		SDL_Texture* tex = IMG_LoadTexture(renderer, path.c_str());
		if(!tex) return nullptr;
		float w = 0, h = 0;
		SDL_GetTextureSize(tex, &w, &h);
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
		return std::unique_ptr<Texture>(new Sdl3Texture(tex, static_cast<int>(w), static_cast<int>(h)));
	}

	std::unique_ptr<Texture> create_texture(const void* pixels,
		int width, int height, int pitch) override {
		SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
			SDL_TEXTUREACCESS_STATIC, width, height);
		if(!tex) return nullptr;
		if(!SDL_UpdateTexture(tex, nullptr, pixels, pitch)) {
			SDL_DestroyTexture(tex);
			return nullptr;
		}
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
		return std::unique_ptr<Texture>(new Sdl3Texture(tex, width, height));
	}

	std::unique_ptr<Font> load_font(const std::string& path, int pt_size) override {
		TTF_Font* font = TTF_OpenFont(path.c_str(), static_cast<float>(pt_size));
		if(!font) return nullptr;
		return std::unique_ptr<Font>(new Sdl3Font(font));
	}

	TextMetrics measure_text(const Font& font, const std::string& text) override {
		auto* f = dynamic_cast<const Sdl3Font*>(&font);
		TextMetrics metrics;
		if(!f || !f->font || text.empty()) return metrics;
		TTF_GetStringSize(f->font, text.c_str(), text.size(), &metrics.width, &metrics.height);
		return metrics;
	}

	void draw_text(RenderTarget& target, const Font& font,
		const std::string& text, int x, int y, Color colour) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		auto* f = dynamic_cast<const Sdl3Font*>(&font);
		if(!f || !f->font || text.empty()) return;
		auto* cached = f->get_cached_text(rt.renderer, text, colour);
		if(!cached || !cached->texture) return;
		SDL_FRect dst{static_cast<float>(x), static_cast<float>(y),
			static_cast<float>(cached->w), static_cast<float>(cached->h)};
		SDL_RenderTexture(rt.renderer, cached->texture, nullptr, &dst);
	}

	void push_clip(RenderTarget& target, Rect rect) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		rt.clip_stack.push_back(SDL_Rect{rect.left, rect.top, rect.width(), rect.height()});
		SDL_SetRenderClipRect(rt.renderer, &rt.clip_stack.back());
	}

	void pop_clip(RenderTarget& target) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		if(!rt.clip_stack.empty()) rt.clip_stack.pop_back();
		if(rt.clip_stack.empty())
			SDL_SetRenderClipRect(rt.renderer, nullptr);
		else
			SDL_SetRenderClipRect(rt.renderer, &rt.clip_stack.back());
	}

	std::unique_ptr<RenderTarget> create_render_target(int width, int height) override {
		SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
			SDL_TEXTUREACCESS_TARGET, width, height);
		if(!tex) return nullptr;
		SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
		return std::unique_ptr<RenderTarget>(
			new Sdl3RenderTarget(renderer, tex, width, height, true));
	}

	void begin_target(RenderTarget& target) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderTarget(rt.renderer, rt.texture);
		SDL_SetRenderClipRect(rt.renderer, rt.clip_stack.empty() ? nullptr : &rt.clip_stack.back());
	}

	void end_target() override {
		SDL_SetRenderTarget(renderer, nullptr);
		SDL_SetRenderClipRect(renderer, nullptr);
	}

	void draw_render_target(RenderTarget& dest, const RenderTarget& src,
		Rect source, Rect destRect, BlendMode mode, Color tint) override {
		auto& d = static_cast<Sdl3RenderTarget&>(dest);
		auto& s = static_cast<const Sdl3RenderTarget&>(src);
		if(!s.texture) return;
		SDL_SetRenderDrawBlendMode(d.renderer, to_sdl_blend(mode));
		SDL_SetTextureColorMod(s.texture, tint.r, tint.g, tint.b);
		SDL_SetTextureAlphaMod(s.texture, tint.a);
		SDL_FRect srcr = to_frect(source);
		SDL_FRect dstr = to_frect(destRect);
		SDL_RenderTexture(d.renderer, s.texture, &srcr, &dstr);
		SDL_SetTextureColorMod(s.texture, 255, 255, 255);
		SDL_SetTextureAlphaMod(s.texture, 255);
	}

	void present(RenderTarget& target) override {
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_RenderPresent(rt.renderer);
	}

private:
	SDL_Renderer* renderer = nullptr;

	static std::vector<SDL_FPoint> ellipse_points(Rect rect, int segments = 48) {
		std::vector<SDL_FPoint> pts;
		pts.reserve(segments);
		float cx = (rect.left + rect.right) / 2.0f;
		float cy = (rect.top + rect.bottom) / 2.0f;
		float rx = rect.width() / 2.0f;
		float ry = rect.height() / 2.0f;
		for(int i = 0; i < segments; ++i) {
			float t = 2.0f * 3.14159265358979323846f * i / segments;
			pts.push_back(SDL_FPoint{cx + rx * std::cos(t), cy + ry * std::sin(t)});
		}
		return pts;
	}

	static std::vector<SDL_FPoint> round_rect_points(Rect rect, int radius, int corner_segments = 8) {
		int r = std::max(0, std::min(radius, std::min(rect.width(), rect.height()) / 2));
		if(r == 0) {
			return {
				SDL_FPoint{static_cast<float>(rect.left), static_cast<float>(rect.top)},
				SDL_FPoint{static_cast<float>(rect.right), static_cast<float>(rect.top)},
				SDL_FPoint{static_cast<float>(rect.right), static_cast<float>(rect.bottom)},
				SDL_FPoint{static_cast<float>(rect.left), static_cast<float>(rect.bottom)},
			};
		}
		std::vector<SDL_FPoint> pts;
		auto arc = [&](float cx, float cy, float start) {
			for(int i = 0; i <= corner_segments; ++i) {
				float t = start + (3.14159265358979323846f / 2.0f) * i / corner_segments;
				pts.push_back(SDL_FPoint{cx + r * std::cos(t), cy + r * std::sin(t)});
			}
		};
		float left = static_cast<float>(rect.left + r);
		float right = static_cast<float>(rect.right - r);
		float top = static_cast<float>(rect.top + r);
		float bottom = static_cast<float>(rect.bottom - r);
		arc(right, top, -3.14159265358979323846f / 2.0f); // top-right
		arc(right, bottom, 0.0f);                          // bottom-right
		arc(left, bottom, 3.14159265358979323846f / 2.0f); // bottom-left
		arc(left, top, 3.14159265358979323846f);           // top-left
		return pts;
	}

	void fill_polygon(RenderTarget& target, const std::vector<SDL_FPoint>& points, Color colour) {
		if(points.size() < 3) return;
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawBlendMode(rt.renderer, SDL_BLENDMODE_BLEND);
		std::vector<SDL_Vertex> verts;
		verts.reserve(points.size());
		SDL_FColor fc = to_fcolor(colour);
		for(const auto& p : points)
			verts.push_back(SDL_Vertex{p, fc, SDL_FPoint{0.0f, 0.0f}});
		std::vector<int> indices;
		indices.reserve((points.size() - 2) * 3);
		for(size_t i = 1; i + 1 < points.size(); ++i) {
			indices.push_back(0);
			indices.push_back(static_cast<int>(i));
			indices.push_back(static_cast<int>(i + 1));
		}
		SDL_RenderGeometry(rt.renderer, nullptr, verts.data(),
			static_cast<int>(verts.size()), indices.data(), static_cast<int>(indices.size()));
	}

	void frame_polygon(RenderTarget& target, const std::vector<SDL_FPoint>& points, Color colour) {
		if(points.size() < 2) return;
		auto& rt = static_cast<Sdl3RenderTarget&>(target);
		SDL_SetRenderDrawBlendMode(rt.renderer, SDL_BLENDMODE_BLEND);
		SDL_SetRenderDrawColor(rt.renderer, colour.r, colour.g, colour.b, colour.a);
		for(size_t i = 0; i < points.size(); ++i) {
			const auto& a = points[i];
			const auto& b = points[(i + 1) % points.size()];
			SDL_RenderLine(rt.renderer, a.x, a.y, b.x, b.y);
		}
	}
};

} // namespace

Window::Window(const char* title, int width, int height) {
	if(!SDL_Init(SDL_INIT_VIDEO))
		throw std::runtime_error(std::string("SDL_Init failed: ") + SDL_GetError());

	SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
	if(!SDL_CreateWindowAndRenderer(title, width, height, flags, &window_, &renderer_)) {
		std::string err = SDL_GetError();
		SDL_Quit();
		throw std::runtime_error("SDL_CreateWindowAndRenderer failed: " + err);
	}

	int out_w = 0, out_h = 0;
	SDL_GetRenderOutputSize(renderer_, &out_w, &out_h);
	renderer_impl_.reset(new Sdl3Renderer(renderer_));
	target_.reset(new Sdl3RenderTarget(renderer_, nullptr, out_w, out_h, false));

	if(!TTF_Init()) {
		std::string err = SDL_GetError();
		renderer_impl_.reset();
		target_.reset();
		SDL_DestroyRenderer(renderer_);
		SDL_DestroyWindow(window_);
		SDL_Quit();
		throw std::runtime_error("TTF_Init failed: " + err);
	}
}

Window::~Window() {
	renderer_impl_.reset();
	target_.reset();
	TTF_Quit();
	if(renderer_) SDL_DestroyRenderer(renderer_);
	if(window_) SDL_DestroyWindow(window_);
	SDL_Quit();
}

bool Window::poll_event(InputEvent& out) {
	SDL_Event event;
	while(SDL_PollEvent(&event)) {
		bool have = true;
		switch(event.type) {
			case SDL_EVENT_QUIT:
				out.type = InputType::Quit;
				break;
			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				out.type = event.type == SDL_EVENT_KEY_DOWN ? InputType::KeyDown : InputType::KeyUp;
				out.key = static_cast<int>(event.key.key);
				out.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
				out.ctrl = (event.key.mod & SDL_KMOD_CTRL) != 0;
				out.alt = (event.key.mod & SDL_KMOD_ALT) != 0;
				out.meta = (event.key.mod & SDL_KMOD_GUI) != 0;
				break;
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
				out.type = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? InputType::MouseDown : InputType::MouseUp;
				out.mouse_button = event.button.button;
				out.x = static_cast<int>(event.button.x);
				out.y = static_cast<int>(event.button.y);
				break;
			case SDL_EVENT_MOUSE_MOTION:
				out.type = InputType::MouseMove;
				out.x = static_cast<int>(event.motion.x);
				out.y = static_cast<int>(event.motion.y);
				break;
			case SDL_EVENT_MOUSE_WHEEL:
				out.type = InputType::MouseWheel;
				out.dx = static_cast<int>(event.wheel.x);
				out.dy = static_cast<int>(event.wheel.y);
				break;
			case SDL_EVENT_WINDOW_RESIZED:
			case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: {
				out.type = InputType::Resize;
				int w = 0, h = 0;
				SDL_GetRenderOutputSize(renderer_, &w, &h);
				if(target_) static_cast<Sdl3RenderTarget&>(*target_).update_size(w, h);
				out.x = w;
				out.y = h;
				break;
			}
			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				out.type = InputType::FocusGained;
				break;
			case SDL_EVENT_WINDOW_FOCUS_LOST:
				out.type = InputType::FocusLost;
				break;
			case SDL_EVENT_TEXT_INPUT:
				out.type = InputType::TextInput;
				std::snprintf(out.text, sizeof(out.text), "%s", event.text.text);
				break;
			default:
				have = false;
				break;
		}
		if(have) return true;
	}
	return false;
}

void Window::present() {
	renderer_impl_->present(*target_);
}

void Window::delay(uint32_t ms) {
	SDL_Delay(ms);
}

int Window::width() const {
	return target_ ? target_->width() : 0;
}

int Window::height() const {
	return target_ ? target_->height() : 0;
}

const char* Window::video_driver() const {
	return SDL_GetCurrentVideoDriver();
}

const char* Window::renderer_name() const {
	return renderer_ ? SDL_GetRendererName(renderer_) : "none";
}

IRenderer& Window::renderer() {
	return *renderer_impl_;
}

RenderTarget& Window::target() {
	return *target_;
}

} // namespace sdl3
} // namespace gfx
} // namespace boe
