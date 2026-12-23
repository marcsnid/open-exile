//
//  renderer.hpp
//  BoE — backend-agnostic renderer interface
//

#ifndef BOE_GFX_BACKEND_RENDERER_HPP
#define BOE_GFX_BACKEND_RENDERER_HPP

#include "gfx/backend/types.hpp"

#include <memory>
#include <string>

namespace boe {
namespace gfx {

struct TextMetrics {
	int width = 0;
	int height = 0;
};

class IRenderer {
public:
	virtual ~IRenderer() = default;

	virtual void clear(RenderTarget& target, Color colour) = 0;

	virtual void fill_rect(RenderTarget& target, Rect rect, Color colour) = 0;
	virtual void frame_rect(RenderTarget& target, Rect rect, Color colour) = 0;
	virtual void fill_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) = 0;
	virtual void frame_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) = 0;
	virtual void fill_circle(RenderTarget& target, Rect rect, Color colour) = 0;
	virtual void frame_circle(RenderTarget& target, Rect rect, Color colour) = 0;

	virtual void draw_line(RenderTarget& target, int x1, int y1, int x2, int y2,
		int thickness, Color colour, BlendMode mode = BlendMode::None) = 0;

	virtual void draw_texture(RenderTarget& target, const Texture& texture,
		Rect source, Rect dest, BlendMode mode = BlendMode::None,
		Color tint = WHITE) = 0;

	// Draws a texture region through a stencil mask (replaces the old mask
	// fragment shader): source pixels are kept where the mask is black.
	virtual void draw_masked_texture(RenderTarget& target, const Texture& texture,
		Rect source, const Texture& mask, Rect dest, Color tint = WHITE) = 0;

	// Texture creation/loading. The renderer owns the GPU resources; the
	// returned handles own the backend object and destroy it on release.
	virtual std::unique_ptr<Texture> load_texture(const std::string& path) = 0;
	virtual std::unique_ptr<Texture> create_texture(const void* pixels,
		int width, int height, int pitch) = 0;

	// Text. A future optimization will add a glyph cache; the interface is
	// intentionally small so the backend can change its text implementation.
	virtual std::unique_ptr<Font> load_font(const std::string& path, int pt_size) = 0;
	virtual TextMetrics measure_text(const Font& font, const std::string& text) = 0;
	virtual void draw_text(RenderTarget& target, const Font& font,
		const std::string& text, int x, int y, Color colour) = 0;

	virtual void push_clip(RenderTarget& target, Rect rect) = 0;
	virtual void pop_clip(RenderTarget& target) = 0;

	// Offscreen layers. The game's *_gworld() render textures map onto these.
	virtual std::unique_ptr<RenderTarget> create_render_target(int width, int height) = 0;
	virtual void begin_target(RenderTarget& target) = 0;
	virtual void end_target() = 0;
	virtual void draw_render_target(RenderTarget& dest, const RenderTarget& src,
		Rect source, Rect destRect, BlendMode mode = BlendMode::None,
		Color tint = WHITE) = 0;

	// Swap/present; only meaningful for window targets.
	virtual void present(RenderTarget& target) = 0;
};

} // namespace gfx
} // namespace boe

#endif
