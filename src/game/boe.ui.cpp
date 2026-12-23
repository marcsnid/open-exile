//
//  boe.ui.cpp
//  BoE
//
//  Created by Celtic Minstrel on 20-01-27.
//
//

#include "client/display.hpp"
#include "boe.ui.hpp"

#include <numeric>
#include <cstdio>
#include <cstdlib>
#include "tools/enum_map.hpp"
#include "boe.consts.hpp"
#include "boe.locutils.hpp"
#include "boe.graphics.hpp"
#include "gfx/render_shapes.hpp"
#include "gfx/render_image.hpp"
#include "gfx/render_text.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "mathutil.hpp"
#include "sounds.hpp"
#include "winutil.hpp"

namespace UI {
	cToolbar toolbar;
}
ui::RenderTexture& cToolbar::cache()
{
	static ui::RenderTexture instance;
	return instance;
}

// The location of each UI area
enum_map(eGuiArea, rectangle) win_to_rects = {
	{7,19,358,298},      // terrain view
	{385,19,423,285},    // action buttons
	{7,305,123,576},     // pc stats area
	{132,305,276,576},   // inventory area
	{360,19,381,298},    // info bar
	{285,305,423,561},   // text transcript
};

// Get the location of the button icon in buttons.png.
static location btn_pos(eToolbarButton icon) {
	location pos;
	pos.x = icon % 6;
	pos.y = icon / 6;
	return pos;
}

// Labels for the small half-height buttons. Their old 32x16 icons were baked
// bitmap lettering: it blurs the moment the UI is scaled, and on a HiDPI display
// it looks worse. These are drawn with the real font instead, so they stay crisp
// at every UI scale. Keep them short - a small button is 19x19 design units.
static const char* toolbar_label(eToolbarButton btn) {
	switch(btn) {
		case TOOLBAR_WAIT: return "Wait";
		case TOOLBAR_END: return "End";
		case TOOLBAR_SHOOT: return "Fire";
		case TOOLBAR_ACT: return "Act";
		case TOOLBAR_USE: return "Use";
		case TOOLBAR_MAP: return "Map";
		case TOOLBAR_CANCEL: return "Back";
		default: return "";
	}
}

// The list of buttons for each mode
static const std::vector<eToolbarButton> out_buttons = {TOOLBAR_MAGE, TOOLBAR_PRIEST, TOOLBAR_LOOK, TOOLBAR_CAMP, TOOLBAR_SCROLL, TOOLBAR_SAVE, TOOLBAR_LOAD};
static const std::vector<eToolbarButton> town_buttons = {TOOLBAR_MAGE, TOOLBAR_PRIEST, TOOLBAR_LOOK, TOOLBAR_TALK, TOOLBAR_HAND, TOOLBAR_USE, TOOLBAR_MAP, TOOLBAR_SWORD};
static const std::vector<eToolbarButton> fight_buttons = {TOOLBAR_MAGE, TOOLBAR_PRIEST, TOOLBAR_LOOK, TOOLBAR_SHIELD, TOOLBAR_BAG, TOOLBAR_WAIT, TOOLBAR_SHOOT, TOOLBAR_END, TOOLBAR_ACT};

// Source rects for each button type in buttons.png.
static const rectangle btn_src_rects[] = {{0,0,38,38}, {0,38,19,76}, {19,38,38,76}};

eToolbarButton cToolbar::button_hit(ui::RenderTarget& win, location click, cFramerateLimiter& fps_limiter) {
	// The HUD remake: the old toolbar is retired; the new action tray arrives
	// in phase 2.
	return TOOLBAR_NONE;
	rectangle dest_rect = win_to_rects[WINRECT_ACTBTNS];
	click.x -= dest_rect.left;
	click.y -= dest_rect.top;
	if(click.in(total_rect)) {
		for(int i = 0; i < toolbar.size(); i++) {
			if(click.in(toolbar[i].bounds)) {
				ui::Event e;
				bool done = false, clicked = false;
				display().use_design_view();
				active = i;
				while(!done){
					redraw_screen(REFRESH_NONE);
					while(display().poll_event(e)) {
						if(e.type == ui::Event::MouseButtonReleased){
							done = true;
							location clickPos(e.mouseButton.x, e.mouseButton.y);
							clickPos = display().to_design_units(clickPos);
							clickPos.x -= dest_rect.left;
							clickPos.y -= dest_rect.top;
							clicked = toolbar[i].bounds.contains(clickPos);
							active = -1;
							break;
						} else if(e.type == ui::Event::MouseMoved){
							location toPos(e.mouseMove.x, e.mouseMove.y);
							toPos = win.mapPixelToCoords(toPos);
							toPos.x -= dest_rect.left;
							toPos.y -= dest_rect.top;
							active = toolbar[i].bounds.contains(toPos) ? i : -1;
						}
					}
					fps_limiter.frame_finished();
				}
				play_sound(37, time_in_ticks(5));
				redraw_screen(REFRESH_NONE);
				if(clicked) return toolbar[i].btn;
				return TOOLBAR_CANCEL;
			}
		}
	}
	return TOOLBAR_NONE;
}

cToolbar::eMode cToolbar::get_mode() {
	if(is_combat()) return COMBAT;
	if(is_town()) return TOWN;
	return OUTDOORS;
}

void cToolbar::init() {
	eMode mode = get_mode();
	if(mode == cur_mode) return;
	cur_mode = mode;
	switch(mode) {
		case UNKNOWN: case OUTDOORS:
			place_buttons(out_buttons);
			break;
		case TOWN:
			place_buttons(town_buttons);
			break;
		case COMBAT:
			place_buttons(fight_buttons);
			break;
	}
	draw_buttons();
	// Calculate total bounds
	if(toolbar.empty()) return;
	total_rect = std::accumulate(toolbar.begin() + 1, toolbar.end(), toolbar[0].bounds, [](const rectangle& accum, const cButton& next) {
		return rectunion(accum, next.bounds);
	});
}

void cToolbar::place_buttons(const std::vector<eToolbarButton>& src) {
	// Calculate the positions of the toolbar buttons
	toolbar.clear();
	int offset = 0;
	bool bottom_half = false;
	for(eToolbarButton btn : src) {
		location slot = btn_pos(btn);
		cButton btn_info;
		btn_info.btn = btn;
		if(slot.y == 2) {
			// Small button (3rd row)
			btn_info.type = bottom_half ? BTN_SM_LO : BTN_SM_HI;
			btn_info.bounds = {0,0,19,38};
			if(bottom_half) {
				btn_info.bounds.offset(0,19);
				bottom_half = false;
			} else bottom_half = true;
		} else {
			// Large button (1st & 2nd rows)
			btn_info.type = BTN_LG;
			btn_info.bounds = {0,0,38,38};
		}
		btn_info.bounds.offset(offset, 0);
		if(btn_info.type != BTN_SM_HI) offset += 38;
		toolbar.push_back(btn_info);
	}
}

void cToolbar::draw_buttons() {
	// Draw the buttons into the cache
	static bool inited = false;
	if(!inited) {
		inited = true;
		// TODO: Possibly this should be based on total_rect instead of hard-coded?
		cache().create(266, 38);
		cache().clear(ui::Color::Black);
	}
	ui::Texture& buttons_gworld = *ResMgr::graphics.get("buttons");
	for(const auto& btn : toolbar) {
		rectangle icon_rect = {0, 0, 32, 32}, to_rect = btn.bounds;
		location slot = btn_pos(btn.btn);
		// Small buttons are half the height, so the icon is also half the height
		if(btn.type != BTN_LG) icon_rect.bottom /= 2;
		// buttons.png consists of 1 row of 38x38 buttons, two rows of 32x32 icons, and one row of 32x16 icons.
		icon_rect.offset(32 * slot.x, 38 + 32 * slot.y);
		rect_draw_some_item(buttons_gworld, btn_src_rects[btn.type], cache(), to_rect);
		if(btn.type == BTN_LG) {
			to_rect.inset(3,3);
			rect_draw_some_item(buttons_gworld, icon_rect, cache(), to_rect, ui::BlendAlpha);
		}
		// Small buttons get their label drawn as text by draw() instead.
	}
	cache().display();
}

void cToolbar::draw(ui::RenderTarget& targ) {
	// The HUD remake: the old toolbar is retired.
	return;
	init();
	
	// Determine actual rect
	rectangle to = win_to_rects[WINRECT_ACTBTNS];
	to.width() = total_rect.width();
	
	// Prepare background for additive blending
	fill_rect(targ, to, ui::Color::Black);
	if(active >= 0 && active < toolbar.size()) {
		rectangle press_rect = toolbar[active].bounds;
		press_rect.offset(win_to_rects[WINRECT_ACTBTNS].topLeft());
		fill_rect(targ, press_rect, ui::Color::Blue);
	}
	
	// Add the cached toolbar over the background
	rect_draw_some_item(cache().getTexture(), rectangle(cache()), targ, to, ui::BlendAdd);

	// Render the small-button labels as real text on top of the frames. They are
	// drawn straight onto the target (not into the cache) so they go through the
	// scale-aware text path and stay sharp.
	TextStyle label_style;
	label_style.font = FONT_PLAIN;
	label_style.pointSize = 7;
	label_style.lineHeight = 8;
	label_style.colour = Colours::WHITE;
	for(const auto& btn : toolbar) {
		if(btn.type == BTN_LG) continue;
		const char* label = toolbar_label(btn.btn);
		if(!label || !*label) continue;
		rectangle label_rect = btn.bounds;
		label_rect.offset(to.topLeft());
		// eTextMode::CENTRE puts the text at mid - (4 * width) / 9 instead of
		// mid - width / 2, so every centred string sits a few pixels right of
		// centre. Pre-shift the rect to cancel it exactly, keeping CENTRE's
		// vertical placement (which the labels relied on).
		//
		// The width that matters is the one the glyphs actually occupy at the
		// size they are drawn (pointSize * ui scale), not the width measured at
		// the raw point size: font metrics do not scale linearly, and the error
		// is what leaves the label visibly right of centre.
		int measured_width = static_cast<int>(string_length(label, label_style));
		ui::Text probe;
		label_style.applyTo(probe, get_ui_scale());
		std::string label_str(label);
		probe.setString(ui::String::fromUtf8(label_str.begin(), label_str.end()));
		double drawn_width = probe.getLocalBounds().width / get_ui_scale();
		int dx = static_cast<int>(std::lround((measured_width - drawn_width) / 2.0 - measured_width / 18.0));
		// The measured width excludes the glyph's left side bearing, so the ink
		// starts inside the box and reads as right of centre; nudge by the bearing
		// (one design unit at this font size) to centre the visible pixels.
		dx -= 1;
		label_rect.left += dx;
		label_rect.right += dx;
		win_draw_string(targ, label_rect, label, eTextMode::CENTRE, label_style);
	}
}
