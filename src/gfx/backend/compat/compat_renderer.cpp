//
//  compat_renderer.cpp
//  BoE — transitional SDL3 implementation of IRenderer
//

#include "gfx/backend/compat/compat_renderer.hpp"
#include "gfx/backend/compat/compat_shapes.hpp"

#include <ui/OpenGL.hpp>

#include <cmath>
#include <cstdlib>

// Defined in render_image.cpp; activates the SDL3/OpenGL context for drawing.
void setActiveRenderTarget(ui::RenderTarget& where);

namespace boe {
namespace gfx {

namespace {

void fill_shape(CompatRenderTarget& target, ui::Shape& shape, int x, int y, Color colour) {
	shape.setPosition(static_cast<float>(x), static_cast<float>(y));
	shape.setFillColor(to_ui(colour));
	// RenderTarget::draw() sets the render target, scissor and view itself.
	target.get()->draw(shape);
}

void frame_shape(CompatRenderTarget& target, ui::Shape& shape, int x, int y, Color colour) {
	shape.setPosition(static_cast<float>(x), static_cast<float>(y));
	shape.setOutlineColor(to_ui(colour));
	shape.setFillColor(ui::Color::Transparent);
	shape.setOutlineThickness(-1.0f);
	target.get()->draw(shape);
}

ui::IntRect to_int_rect(Rect r) {
	return ui::IntRect(r.left, r.top, r.width(), r.height());
}

} // namespace

void CompatRenderer::clear(RenderTarget& target, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	rt.get()->clear(to_ui(colour));
}

void CompatRenderer::fill_rect(RenderTarget& target, Rect rect, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	ui::RectangleShape fill(ui::Vector2f(rect.width(), rect.height()));
	fill_shape(rt, fill, rect.left, rect.top, colour);
}

void CompatRenderer::frame_rect(RenderTarget& target, Rect rect, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	ui::RectangleShape frame(ui::Vector2f(rect.width(), rect.height()));
	frame_shape(rt, frame, rect.left, rect.top, colour);
}

void CompatRenderer::fill_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	compat::RoundRectShape fill(ui::Vector2f(rect.width(), rect.height()), radius);
	fill_shape(rt, fill, rect.left, rect.top, colour);
}

void CompatRenderer::frame_roundrect(RenderTarget& target, Rect rect, int radius, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	compat::RoundRectShape frame(ui::Vector2f(rect.width(), rect.height()), radius);
	frame_shape(rt, frame, rect.left, rect.top, colour);
}

void CompatRenderer::fill_circle(RenderTarget& target, Rect rect, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	compat::EllipseShape fill(ui::Vector2f(rect.width(), rect.height()));
	fill_shape(rt, fill, rect.left, rect.top, colour);
}

void CompatRenderer::frame_circle(RenderTarget& target, Rect rect, Color colour) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	compat::EllipseShape frame(ui::Vector2f(rect.width(), rect.height()));
	frame_shape(rt, frame, rect.left, rect.top, colour);
}

void CompatRenderer::draw_line(RenderTarget& target, int x1, int y1, int x2, int y2,
	int thickness, Color colour, BlendMode mode) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	ui::Color ui_colour = to_ui(colour);
	if(thickness <= 1) {
		ui::VertexArray line(ui::LinesStrip, 2);
		line[0].position = ui::Vector2f(static_cast<float>(x1), static_cast<float>(y1));
		line[0].color = ui_colour;
		line[1].position = ui::Vector2f(static_cast<float>(x2), static_cast<float>(y2));
		line[1].color = ui_colour;
		rt.get()->draw(line, to_ui_blend(mode));
		return;
	}

	// SDL_RenderLine is always one pixel wide, so a thick line is a quad built
	// from the segment's normal. The targeting line asks for 4px and used to
	// silently render as a hairline.
	float dx = static_cast<float>(x2 - x1);
	float dy = static_cast<float>(y2 - y1);
	float len = std::sqrt(dx * dx + dy * dy);
	if(len < 0.001f) return;
	float nx = -dy / len * (thickness * 0.5f);
	float ny = dx / len * (thickness * 0.5f);

	ui::VertexArray quad(ui::TriangleStrip, 4);
	quad[0].position = ui::Vector2f(static_cast<float>(x1) + nx, static_cast<float>(y1) + ny);
	quad[1].position = ui::Vector2f(static_cast<float>(x1) - nx, static_cast<float>(y1) - ny);
	quad[2].position = ui::Vector2f(static_cast<float>(x2) + nx, static_cast<float>(y2) + ny);
	quad[3].position = ui::Vector2f(static_cast<float>(x2) - nx, static_cast<float>(y2) - ny);
	for(int i = 0; i < 4; i++) quad[i].color = ui_colour;
	rt.get()->draw(quad, to_ui_blend(mode));
}

void CompatRenderer::draw_texture(RenderTarget& target, const Texture& texture,
	Rect source, Rect dest, BlendMode mode, Color tint) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	auto* view = dynamic_cast<const CompatTextureView*>(&texture);
	if(!view || !view->get()) return;
	ui::Sprite sprite(*view->get());
	sprite.setTextureRect(to_int_rect(source));
	sprite.setPosition(static_cast<float>(dest.left), static_cast<float>(dest.top));
	if(source.width() > 0 && source.height() > 0)
		sprite.setScale(static_cast<float>(dest.width()) / source.width(),
			static_cast<float>(dest.height()) / source.height());
	sprite.setColor(to_ui(tint));
	if(std::getenv("BOE_DEBUG_RENDER") && (source.width() == 278 || dest.width() == 602)) {
		float sxv = 1, syv = 1;
		SDL_GetRenderScale(rt.get()->getRenderer(), &sxv, &syv);
		SDL_Rect vp{}; SDL_GetRenderViewport(rt.get()->getRenderer(), &vp);
		std::cerr << "STARTUPBLIT dst=" << dest.left << "," << dest.top
			<< " " << dest.width() << "x" << dest.height()
			<< " scale=" << sxv << "," << syv
			<< " viewport=" << vp.x << "," << vp.y << " " << vp.w << "x" << vp.h << std::endl;
	}
	if(std::getenv("BOE_DEBUG_RENDER") && (source.width() == 278 || dest.width() == 278)) {
		std::cerr << "CompatRenderer::draw_texture src=" << source.width() << "x" << source.height()
			<< " dst=" << dest.width() << "x" << dest.height()
			<< " tex=" << view->get()->getSize().x << "x" << view->get()->getSize().y
			<< " target=" << (void*)SDL_GetRenderTarget(rt.get()->getRenderer())
			<< " blend=" << (int)mode << std::endl;
	}
	rt.get()->draw(sprite, to_ui_blend(mode));
}

void CompatRenderer::draw_masked_texture(RenderTarget& target, const Texture& texture,
	Rect source, const Texture& mask, Rect dest, Color tint) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	auto* view = dynamic_cast<const CompatTextureView*>(&texture);
	auto* maskView = dynamic_cast<const CompatTextureView*>(&mask);
	if(!view || !view->get() || !maskView || !maskView->get()) return;
	setActiveRenderTarget(*rt.get());
	ui::priv::blit_masked(*rt.get(), *view->get(),
		ui::IntRect(source.left, source.top, source.width(), source.height()),
		*maskView->get(),
		ui::Vector2f(static_cast<float>(dest.left), static_cast<float>(dest.top)),
		ui::Vector2f(static_cast<float>(dest.width()), static_cast<float>(dest.height())),
		to_ui(tint));
}

std::unique_ptr<Texture> CompatRenderer::load_texture(const std::string&) {
	// The game still loads textures through SDL3's ResMgr; this becomes
	// meaningful when ResMgr is ported to backend handles.
	return nullptr;
}

std::unique_ptr<Texture> CompatRenderer::create_texture(const void*, int, int, int) {
	return nullptr;
}

std::unique_ptr<Font> CompatRenderer::load_font(const std::string&, int) {
	return nullptr;
}

TextMetrics CompatRenderer::measure_text(const Font&, const std::string&) {
	return {};
}

void CompatRenderer::draw_text(RenderTarget&, const Font&, const std::string&, int, int, Color) {
	// The game still uses SDL3 text directly; ported in the next slice.
}

void CompatRenderer::push_clip(RenderTarget& target, Rect rect) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	ui::RenderTarget* t = rt.get();
	setActiveRenderTarget(*t);
	rectangle r = to_rectangle(rect);
	r &= rectangle(*t);
	location a = r.topLeft();
	location b = r.bottomRight();
	a = t->mapCoordsToPixel({static_cast<float>(a.x), static_cast<float>(a.y)});
	b = t->mapCoordsToPixel({static_cast<float>(b.x), static_cast<float>(b.y)});
	// mapCoordsToPixel yields device-space corners; snap them exactly like the
	// draw paths snap rect edges so the scissor agrees with the geometry.
	float ax = ui::priv::snapDeviceEdge(static_cast<float>(a.x));
	float ay = ui::priv::snapDeviceEdge(static_cast<float>(a.y));
	float bx = ui::priv::snapDeviceEdge(static_cast<float>(b.x));
	float by = ui::priv::snapDeviceEdge(static_cast<float>(b.y));
	ui::IntRect scissor{static_cast<int>(std::min(ax, bx)), static_cast<int>(std::min(ay, by)),
		static_cast<int>(std::abs(bx - ax)), static_cast<int>(std::abs(by - ay))};
	t->setScissor(scissor);
}

void CompatRenderer::pop_clip(RenderTarget& target) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	setActiveRenderTarget(*rt.get());
	rt.get()->clearScissor();
}

std::unique_ptr<RenderTarget> CompatRenderer::create_render_target(int width, int height) {
	auto rt = std::unique_ptr<ui::RenderTexture>(new ui::RenderTexture);
	if(!rt->create(static_cast<unsigned>(width), static_cast<unsigned>(height)))
		return nullptr;
	return std::unique_ptr<RenderTarget>(new CompatRenderTarget(std::move(rt)));
}

void CompatRenderer::begin_target(RenderTarget&) {
	// SDL3 targets are passed explicitly; no global target switch is needed.
}

void CompatRenderer::end_target() {
}

void CompatRenderer::draw_render_target(RenderTarget& dest, const RenderTarget& src,
	Rect source, Rect destRect, BlendMode mode, Color tint) {
	auto& d = static_cast<CompatRenderTarget&>(dest);
	auto& s = static_cast<const CompatRenderTarget&>(src);
	const ui::Texture* tex = s.get_texture();
	if(!tex) return;
	ui::Sprite sprite(*tex);
	sprite.setTextureRect(to_int_rect(source));
	sprite.setPosition(static_cast<float>(destRect.left), static_cast<float>(destRect.top));
	if(source.width() > 0 && source.height() > 0)
		sprite.setScale(static_cast<float>(destRect.width()) / source.width(),
			static_cast<float>(destRect.height()) / source.height());
	sprite.setColor(to_ui(tint));
	d.get()->draw(sprite, to_ui_blend(mode));
}

void CompatRenderer::present(RenderTarget& target) {
	auto& rt = static_cast<CompatRenderTarget&>(target);
	if(auto* win = dynamic_cast<ui::RenderWindow*>(rt.get()))
		win->display();
	else if(auto* tex = dynamic_cast<ui::RenderTexture*>(rt.get()))
		tex->display();
}

} // namespace gfx
} // namespace boe
