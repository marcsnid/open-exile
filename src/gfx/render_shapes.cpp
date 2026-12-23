//
//  render_shapes.cpp
//  BoE
//
//  Created by Celtic Minstrel on 17-04-14.
//
//

#include "render_shapes.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <ui/OpenGL.hpp>

#include "gfx/backend/backend.hpp"
#include "gfx/backend/compat/compat_renderer.hpp"
#include "gfx/backend/compat/compat_shapes.hpp"

namespace gfx = boe::gfx;
namespace compat = boe::gfx::compat;

std::map<std::string,ui::Color> colour_map = {
	{"white", Colours::WHITE},
	{"black", Colours::BLACK},
	{"grey", Colours::GREY},
	{"gray", Colours::GREY},
	{"red", Colours::RED},
	{"green", Colours::GREEN},
	{"blue", Colours::BLUE},
	{"teal", Colours::TEAL},
	{"pink", Colours::PINK},
	{"yellow", Colours::YELLOW},
	{"orange", Colours::ORANGE},
	{"light-blue", Colours::LIGHT_BLUE},
	{"shadow", Colours::SHADOW},
	{"title-blue", Colours::TITLE_BLUE},
	{"navy", Colours::NAVY},
	{"dark_blue", Colours::DARK_BLUE},
	{"dark-green", Colours::DARK_GREEN},
	{"light-green", Colours::LIGHT_GREEN},
	{"dark-red", Colours::DARK_RED},
	// Extra Colors
	{"lime", Colours::LIME},
	{"aqua", Colours::AQUA},
	{"fuchsia", Colours::FUCHSIA},
	{"maroon", Colours::MAROON},
	{"olive", Colours::OLIVE},
	{"purple", Colours::PURPLE},
	{"silver", Colours::SILVER}
};

void draw_line(ui::RenderTarget& target, location from, location to, int thickness, ui::Color colour, ui::BlendMode mode) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().draw_line(rt, from.x, from.y, to.x, to.y, thickness,
		gfx::to_color(colour), gfx::to_blend(mode));
}

void fill_rect(ui::RenderTarget& target, rectangle rect, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().fill_rect(rt, gfx::to_rect(rect), gfx::to_color(colour));
}

void frame_rect(ui::RenderTarget& target, rectangle rect, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().frame_rect(rt, gfx::to_rect(rect), gfx::to_color(colour));
}

void fill_roundrect(ui::RenderTarget& target, rectangle rect, int rad, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().fill_roundrect(rt, gfx::to_rect(rect), rad, gfx::to_color(colour));
}

void frame_roundrect(ui::RenderTarget& target, rectangle rect, int rad, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().frame_roundrect(rt, gfx::to_rect(rect), rad, gfx::to_color(colour));
}

void fill_circle(ui::RenderTarget& target, rectangle rect, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().fill_circle(rt, gfx::to_rect(rect), gfx::to_color(colour));
}

void frame_circle(ui::RenderTarget& target, rectangle rect, ui::Color colour) {
	gfx::CompatRenderTarget rt(target);
	gfx::renderer().frame_circle(rt, gfx::to_rect(rect), gfx::to_color(colour));
}

void fill_region(ui::RenderTarget& target, Region& region, ui::Color colour) {
	// SDL3 has no stencil buffer here, so approximate the stencil region by
	// drawing its dark shapes directly. White shapes are holes and are skipped.
	region.fill(target, colour);
}

void Region::fill(ui::RenderTarget& target, ui::Color colour) {
	for(auto& shape : shapes) {
		if(shape->getFillColor() != ui::Color::Black) continue;
		ui::Color old = shape->getFillColor();
		shape->setFillColor(colour);
		target.draw(*shape);
		shape->setFillColor(old);
	}
}

void Region::addEllipse(rectangle frame) {
	compat::EllipseShape* ellipse = new compat::EllipseShape(ui::Vector2f(frame.width(), frame.height()));
	ellipse->setFillColor(ui::Color::Black);
	shapes.push_back(std::shared_ptr<ui::Shape>(ellipse));
}

void Region::addRect(rectangle rect){
	ui::RectangleShape* frame = new ui::RectangleShape(ui::Vector2f(rect.width(), rect.height()));
	frame->setPosition(rect.left, rect.top);
	frame->setFillColor(ui::Color::Black);
	shapes.push_back(std::shared_ptr<ui::Shape>(frame));
}

void Region::clear() {
	shapes.clear();
}

void Region::offset(int x, int y) {
	for(auto shape : shapes) {
		shape->move(x,y);
	}
}

void Region::offset(location off) {
	offset(off.x, off.y);
}

rectangle Region::getEnclosingRect() {
	if(shapes.empty()) return rectangle();
	rectangle bounds = shapes[0]->getGlobalBounds();
	for(size_t i = 0; i < shapes.size(); i++) {
		rectangle shapeRect = shapes[i]->getGlobalBounds();
		if(shapeRect.top < bounds.top) bounds.top = shapeRect.top;
		if(shapeRect.left < bounds.left) bounds.top = shapeRect.top;
		if(shapeRect.bottom > bounds.bottom) bounds.top = shapeRect.top;
		if(shapeRect.right > bounds.right) bounds.top = shapeRect.top;
	}
	return bounds;
}

// We can only use stencil buffer in the main window
// Could request it in dialogs, but currently don't
// SDL3 does not appear to allow requesting it for render textures
void Region::setStencil(ui::RenderWindow& where) {
	where.setActive();
	glClearStencil(0);
	glClear(GL_STENCIL_BUFFER_BIT);
	glEnable(GL_STENCIL_TEST);
	glStencilFunc(GL_ALWAYS, 1, 1);
	for(auto shape : shapes) {
		// Save the colour in case we need to reuse this region
		ui::Color colour = shape->getFillColor();
		if(colour == ui::Color::Black)
			glStencilOp(GL_REPLACE, GL_REPLACE, GL_REPLACE);
		else glStencilOp(GL_ZERO, GL_ZERO, GL_ZERO);
		// Make transparent so we don't overwrite important stuff
		shape->setFillColor(ui::Color::Transparent);
		where.draw(*shape);
		shape->setFillColor(colour);
	}
	glStencilFunc(GL_EQUAL, 1, 1);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

extern std::map<ui::RenderTexture*,rectangle> store_clip_rects;

void clip_rect(ui::RenderTarget& where, rectangle rect) {
	rect &= rectangle(where); // Make sure we don't draw out of bounds

	// Text isn't actually drawn onto Render Textures, so the render texture's clip rect
	// needs to be stored externally to be applied to text later
	if(auto* p = dynamic_cast<ui::RenderTexture*>(&where))
		store_clip_rects[p] = rect;

	gfx::CompatRenderTarget rt(where);
	gfx::renderer().push_clip(rt, gfx::to_rect(rect));
}

void clip_region(ui::RenderWindow& where, Region& region) {
	region.setStencil(where);
}

void undo_clip(ui::RenderTarget& where) {
	if(auto* p = dynamic_cast<ui::RenderTexture*>(&where))
		store_clip_rects.erase(p);

	gfx::CompatRenderTarget rt(where);
	gfx::renderer().pop_clip(rt);
}

Region& Region::operator-=(Region& other) {
	for(auto shape : other.shapes) {
		// TODO: Shouldn't this be done to a copy of the shape instead?
		if(shape->getFillColor() == ui::Color::Black)
			shape->setFillColor(ui::Color::White);
		else shape->setFillColor(ui::Color::Black);
		shapes.push_back(shape);
	}
	return *this;
}
