//
//  render_shapes.hpp
//  BoE
//
//  Created by Celtic Minstrel on 17-04-14.
//
//

#ifndef BoE_RENDER_SHAPES_HPP
#define BoE_RENDER_SHAPES_HPP

#include <vector>
#include <memory>
#include <map>
#include <ui/Graphics/Shape.hpp>
#include "location.hpp"

class Region {
	std::vector<std::shared_ptr<ui::Shape>> shapes;
	void setStencil(ui::RenderWindow& where);
	friend void clip_region(ui::RenderWindow& where, Region& region);
public:
	void addEllipse(rectangle frame);
	void addRect(rectangle rect);
	void fill(ui::RenderTarget& target, ui::Color colour);
	void clear();
	void offset(int x, int y);
	void offset(location off);
	Region& operator-=(Region& other);
	rectangle getEnclosingRect();
};

void fill_rect(ui::RenderTarget& target, rectangle rect, ui::Color colour);
void fill_circle(ui::RenderTarget& target, rectangle rect, ui::Color colour);
void fill_roundrect(ui::RenderTarget& target, rectangle rect, int rad, ui::Color colour);
void fill_region(ui::RenderTarget& target, Region& region, ui::Color colour);

void frame_rect(ui::RenderTarget& target, rectangle rect, ui::Color colour);
void frame_circle(ui::RenderTarget& target, rectangle rect, ui::Color colour);
void frame_roundrect(ui::RenderTarget& target, rectangle rect, int rad, ui::Color colour);

void draw_line(ui::RenderTarget& target, location from, location to, int thickness, ui::Color colour, ui::BlendMode mode = ui::BlendNone);

void clip_rect(ui::RenderTarget& where, rectangle rect);
void clip_region(ui::RenderWindow& where, Region& region);
void undo_clip(ui::RenderTarget& where);

// reference colours for BoE's UI

namespace Colours {
	const ui::Color WHITE = ui::Color(255, 255, 255);
	const ui::Color BLACK = ui::Color(0, 0, 0);
	const ui::Color GREY   { 0x80, 0x80, 0x80};
	const ui::Color RED    { 0xdd, 0x00, 0x00};
	const ui::Color GREEN  { 0x00, 0x88, 0x00};
	const ui::Color BLUE   { 0x00, 0x00, 0xdd};
	const ui::Color TEAL   { 0x59, 0x97, 0x8f};
	const ui::Color PINK   { 0xff, 0x00, 0x99};
	const ui::Color YELLOW { 0xff, 0xff, 0x31};
	const ui::Color ORANGE { 0xff, 0x80, 0x00};
	const ui::Color LIGHT_BLUE { 0xad, 0xd8, 0xe6 }; // Spell points on dark background
	// Text colours for shopping / talking
	// TODO: The Windows version appears to use completely different colours?
	const ui::Color SHADOW      { 0x00, 0x00, 0x68}; // formerly c[3] QD colour = {0,0,26623} (shop/character name shadow, shop subtitle)
	const ui::Color TITLE_BLUE  { 0x00, 0x00, 0xe8}; // formerly c[4] QD colour = {0,0,59391} (shop/character name)
	const ui::Color NAVY        { 0x00, 0x00, 0x39}; // formerly c[2] QD colour = {0,0,14535} (talking text)
	const ui::Color DARK_BLUE   { 0x00, 0x00, 0x80}; // formerly c[1] QD colour = {0,0,32767} (talking text pressed)
	const ui::Color DARK_GREEN  { 0x00, 0x60, 0x00}; // formerly c[5] QD colour = {0,40959,0} (talking buttons)
	const ui::Color LIGHT_GREEN { 0x00, 0xa0, 0x00}; // formerly c[6] QD colour = {0,24575,0} (talking buttons pressed)
	const ui::Color DARK_RED    { 0xa0, 0x00, 0x14}; // formerly c[7] (clickable text, new in OBoE)
	// Extra colors
	const ui::Color LIME { 0x00, 0xFF, 0x00};
	const ui::Color AQUA { 0x00, 0xFF, 0xFF};
	const ui::Color FUCHSIA { 0xFF, 0x00, 0xFF};
	const ui::Color MAROON { 0x80, 0x00, 0x00};
	const ui::Color OLIVE { 0x80, 0x80, 0x00};
	const ui::Color PURPLE { 0x80, 0x00, 0x80};
	const ui::Color SILVER { 0xC0, 0xC0, 0xC0};
}

const ui::Color PRESET_WORD_ON = Colours::DARK_GREEN;
const ui::Color PRESET_WORD_OFF = Colours::LIGHT_GREEN;

const ui::Color CUSTOM_WORD_ON = Colours::DARK_BLUE;
const ui::Color CUSTOM_WORD_OFF = Colours::DARK_RED;


#endif
