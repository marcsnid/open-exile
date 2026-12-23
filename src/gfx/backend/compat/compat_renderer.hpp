//
//  compat_renderer.hpp
//  BoE — transitional SDL3 implementation of IRenderer
//
//  This exists so the game can keep running while the graphics code is ported
//  to the backend-neutral interfaces. It will be deleted once SDL3 reaches
//  parity.
//

#ifndef BOE_GFX_BACKEND_COMPAT_RENDERER_HPP
#define BOE_GFX_BACKEND_COMPAT_RENDERER_HPP

#include <ui/Graphics.hpp>

#include <memory>

#include "gfx/backend/renderer.hpp"
#include "location.hpp"

namespace boe {
namespace gfx {

inline Color to_color(ui::Color c) {
	return Color{c.r, c.g, c.b, c.a};
}

inline ui::Color to_ui(Color c) {
	return ui::Color{c.r, c.g, c.b, c.a};
}

inline Rect to_rect(rectangle r) {
	return Rect{r.left, r.top, r.right, r.bottom};
}

inline rectangle to_rectangle(Rect r) {
	// NOTE: rectangle's aggregate order is (top, left, bottom, right).
	return rectangle{r.top, r.left, r.bottom, r.right};
}

inline BlendMode to_blend(ui::BlendMode m) {
	if(m == ui::BlendNone) return BlendMode::None;
	if(m == ui::BlendAdd) return BlendMode::Add;
	if(m == ui::BlendMultiply) return BlendMode::Multiply;
	return BlendMode::Alpha;
}

inline ui::BlendMode to_ui_blend(BlendMode m) {
	switch(m) {
		case BlendMode::None: return ui::BlendNone;
		case BlendMode::Alpha: return ui::BlendAlpha;
		case BlendMode::Add: return ui::BlendAdd;
		case BlendMode::Multiply:
			return ui::BlendMultiply;
	}
	return ui::BlendNone;
}

class CompatRenderTarget : public RenderTarget {
public:
	explicit CompatRenderTarget(ui::RenderTarget& target) : target(&target) {}
	explicit CompatRenderTarget(std::unique_ptr<ui::RenderTexture> rt)
		: owned(std::move(rt)), target(owned.get()) {}

	int width() const override { return target ? static_cast<int>(target->getSize().x) : 0; }
	int height() const override { return target ? static_cast<int>(target->getSize().y) : 0; }

	ui::RenderTarget* get() const { return target; }
	const ui::Texture* get_texture() const {
		if(!owned) return nullptr;
		return &owned->getTexture();
	}
	bool owns_texture() const { return owned != nullptr; }

private:
	std::unique_ptr<ui::RenderTexture> owned;
	ui::RenderTarget* target = nullptr;
};

class CompatTextureView : public Texture {
public:
	explicit CompatTextureView(const ui::Texture& texture) : texture(&texture) {}
	int width() const override { return texture ? static_cast<int>(texture->getSize().x) : 0; }
	int height() const override { return texture ? static_cast<int>(texture->getSize().y) : 0; }
	const ui::Texture* get() const { return texture; }
private:
	const ui::Texture* texture = nullptr;
};

class CompatRenderer : public IRenderer {
public:
	void clear(RenderTarget& target, Color colour) override;

	void fill_rect(RenderTarget& target, Rect rect, Color colour) override;
	void frame_rect(RenderTarget& target, Rect rect, Color colour) override;
	void fill_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) override;
	void frame_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) override;
	void fill_circle(RenderTarget& target, Rect rect, Color colour) override;
	void frame_circle(RenderTarget& target, Rect rect, Color colour) override;

	void draw_line(RenderTarget& target, int x1, int y1, int x2, int y2,
		int thickness, Color colour, BlendMode mode = BlendMode::None) override;

	void draw_texture(RenderTarget& target, const Texture& texture,
		Rect source, Rect dest, BlendMode mode = BlendMode::None,
		Color tint = WHITE) override;

	void draw_masked_texture(RenderTarget& target, const Texture& texture,
		Rect source, const Texture& mask, Rect dest, Color tint) override;

	std::unique_ptr<Texture> load_texture(const std::string& path) override;
	std::unique_ptr<Texture> create_texture(const void* pixels,
		int width, int height, int pitch) override;

	std::unique_ptr<Font> load_font(const std::string& path, int pt_size) override;
	TextMetrics measure_text(const Font& font, const std::string& text) override;
	void draw_text(RenderTarget& target, const Font& font,
		const std::string& text, int x, int y, Color colour) override;

	void push_clip(RenderTarget& target, Rect rect) override;
	void pop_clip(RenderTarget& target) override;

	std::unique_ptr<RenderTarget> create_render_target(int width, int height) override;
	void begin_target(RenderTarget& target) override;
	void end_target() override;
	void draw_render_target(RenderTarget& dest, const RenderTarget& src,
		Rect source, Rect destRect, BlendMode mode = BlendMode::None,
		Color tint = WHITE) override;

	void present(RenderTarget& target) override;
};

} // namespace gfx
} // namespace boe

#endif
