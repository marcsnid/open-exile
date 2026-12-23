/*
 *  graphtool.cpp
 *  BoE
 *
 *  Created by Celtic Minstrel on 16/04/09.
 *
 */

#include "render_image.hpp"

#include <iostream>
#include <fstream>
#include <filesystem>
#include <cstdio>
#include <cstdlib>

#include "fileio/fileio.hpp"
#include "gfx/render_text.hpp"
#include "gfx/backend/backend.hpp"
#include "gfx/backend/compat/compat_renderer.hpp"
#include "winutil.hpp"

namespace gfx = boe::gfx;

ui::Shader maskShader;
extern fs::path progDir;

void init_shaders() {
	fs::path shaderPath = progDir/"data"/"shaders";
	fs::path fragPath = shaderPath/"mask.frag", vertPath = shaderPath/"mask.vert";
	
	do {
		std::ifstream fin;
		fin.open(fragPath.string().c_str());
		if(!fin.good()) {
			std::cerr << std_fmterr << ": Error loading fragment shader" << fragPath << std::endl;
			break;
		}
		fin.seekg(0, std::ios::end);
		int size = fin.tellg();
		fin.seekg(0);
		char* fbuf = new char[size + 1];
		fbuf[size] = 0;
		fin.read(fbuf, size);
		fbuf[fin.gcount()] = 0;
		fin.close();

		fin.open(vertPath.string().c_str());
		if(!fin.good()) {
			std::cerr << std_fmterr << ": Error loading vertex shader" << vertPath << std::endl;
			delete[] fbuf;
			break;
		}
		fin.seekg(0, std::ios::end);
		size = fin.tellg();
		fin.seekg(0);
		char* vbuf = new char[size + 1];
		vbuf[size] = 0;
		fin.read(vbuf, size);
		vbuf[fin.gcount()] = 0;
	
		if(!maskShader.loadFromMemory(vbuf, fbuf)) {
			std::cerr << "Error: Failed to load shaders from " << shaderPath << "\nVertex:\n" << vbuf << "\nFragment:\n" << fbuf << std::endl;
		}
		delete[] fbuf;
		delete[] vbuf;
	} while(false);
}

void draw_splash(const ui::Texture& splash, ui::RenderTarget& targ, rectangle dest_rect) {
	rectangle from_rect = rectangle(splash);
	targ.clear(ui::Color::Black);
	rect_draw_some_item(splash, from_rect, targ, dest_rect);
	targ.display();
}

static void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::RenderStates mode,ui::Color colour = Colours::WHITE);

void rect_draw_some_item(ui::RenderTarget& targ_gworld,rectangle targ_rect) {
	fill_rect(targ_gworld, targ_rect, ui::Color::Black);
}

void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::BlendMode mode, ui::Color colour){
	rect_draw_some_item(src_gworld, src_rect, targ_gworld, targ_rect, ui::RenderStates(mode), colour);
}

// I added this because I tried using clip_rect to fix missiles/booms and it didn't work.
void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,rectangle in_frame,ui::BlendMode mode,ui::Color colour){
	rectangle targ_clipped = targ_rect & in_frame;
	if(targ_clipped.empty()) return;
	rectangle src_clipped = src_rect;
	src_clipped.top += (targ_clipped.top - targ_rect.top);
	src_clipped.left += (targ_clipped.left - targ_rect.left);
	src_clipped.bottom += (targ_clipped.bottom - targ_rect.bottom);
	src_clipped.right += (targ_clipped.right - targ_rect.right);
	rect_draw_some_item(src_gworld, src_rect, targ_gworld, targ_clipped, ui::RenderStates(mode), colour);
}

// This is the static function that all the overrides call:
void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::RenderStates mode, ui::Color colour) {
	rectangle src_gworld_rect(src_gworld), targ_gworld_rect(targ_gworld);
	src_rect &= src_gworld_rect;
	targ_rect &= targ_gworld_rect;
	if(src_rect.empty() || targ_rect.empty()) return;

	// Normal blits go through the backend seam. The mask path still uses the
	// SDL3 shader directly; that will be handled by SDL_GPU later.
	if(mode.shader == nullptr) {
		gfx::CompatTextureView view(src_gworld);
		gfx::CompatRenderTarget rt(targ_gworld);
		gfx::renderer().draw_texture(rt, view, gfx::to_rect(src_rect),
			gfx::to_rect(targ_rect), gfx::to_blend(mode.blendMode), gfx::to_color(colour));
		return;
	}

	setActiveRenderTarget(targ_gworld);
	ui::Sprite tile(src_gworld, src_rect);
	tile.setPosition(targ_rect.left, targ_rect.top);
	tile.setColor(colour);
	double xScale = targ_rect.width(), yScale = targ_rect.height();
	xScale /= src_rect.width();
	yScale /= src_rect.height();
	tile.setScale(xScale, yScale);
	targ_gworld.draw(tile, mode);
}

void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,const ui::Texture& mask_gworld,ui::RenderTarget& targ_gworld,rectangle targ_rect, ui::Color colour) {
	// Masked blit: keep the source pixels where the mask is black (the old
	// mask.frag shader semantics), now implemented by the SDL3 backend.
	gfx::CompatTextureView view(src_gworld), mask_view(mask_gworld);
	gfx::CompatRenderTarget rt(targ_gworld);
	gfx::renderer().draw_masked_texture(rt, view, gfx::to_rect(src_rect), mask_view,
		gfx::to_rect(targ_rect), gfx::to_color(colour));
}

std::map<ui::RenderTexture*,std::vector<ScaleAwareText>> store_scale_aware_text;
std::map<ui::RenderTexture*,rectangle> store_clip_rects;

static const bool DEBUG_SCALE_AWARE_TEXT = false;

// Stored text is positioned in logical units but rasterised and drawn at the
// destination's device resolution (see draw_scale_aware_text). Clips are still
// applied through the normal clip_rect() path, which works in logical units -
// the view is switched back to the default one for that call, exactly as the
// original code did, because clip_rect() maps through the current view.
static void with_clip(ui::RenderTarget& dest, const ui::View& draw_view, rectangle logical, bool set) {
	if(set) {
		dest.setView(dest.getDefaultView());
		clip_rect(dest, logical);
		dest.setView(draw_view);
	} else {
		undo_clip(dest);
	}
}

static void draw_stored_scale_aware_text(ui::RenderTexture& texture, ui::RenderTarget& dest_window, rectangle targ_rect) {
	ui::View scaled_view = dest_window.getView();
	ui::Vector2f scaled_top_left = scaled_view_top_left(dest_window, scaled_view);
	auto* win = dynamic_cast<ui::RenderWindow*>(&dest_window);
	ui::View text_view = win ? win->getDeviceView() : dest_window.getDefaultView();
	dest_window.setView(text_view);
	float ratio = dest_window.getPixelRatio();
	float ui_scale = static_cast<float>(get_ui_scale());
	std::vector<ScaleAwareText> stored_text = store_scale_aware_text[&texture];
	for(ScaleAwareText text : stored_text){
		ui::Text str_to_draw = text.text;
		rectangle logical_clip;
		if(!text.clip_rect.empty()){
			logical_clip = text.clip_rect;
			logical_clip.offset(targ_rect.left, targ_rect.top);
			logical_clip.top = static_cast<int>(logical_clip.top * ui_scale);
			logical_clip.left = static_cast<int>(logical_clip.left * ui_scale);
			logical_clip.bottom = static_cast<int>(logical_clip.bottom * ui_scale);
			logical_clip.right = static_cast<int>(logical_clip.right * ui_scale);
			logical_clip.offset(scaled_top_left.x, scaled_top_left.y);
			with_clip(dest_window, text_view, logical_clip, true);
		}
		ui::Vector2f position = str_to_draw.getPosition();
		position = position + ui::Vector2f {0.0f+targ_rect.left, 0.0f+targ_rect.top};
		position *= ui_scale;
		position += scaled_top_left;
		position *= ratio;
		// Rounding to whole-number positions *might* avoid unpredictable graphics bugs:
		round_vec(position);
		str_to_draw.setPosition(position);
		if(ratio > 1.0f)
			str_to_draw.setCharacterSize(static_cast<unsigned>(std::lround(str_to_draw.getCharacterSize() * ratio)));
		if(std::getenv("BOE_DEBUG_TEXT2")) {
			SDL_Rect cr{0,0,0,0}; SDL_Rect vp{0,0,0,0}; float sx=1, sy=1;
			SDL_Renderer* r = dest_window.getRenderer();
			SDL_GetRenderClipRect(r, &cr); SDL_GetRenderViewport(r, &vp); SDL_GetRenderScale(r, &sx, &sy);
			std::fprintf(stderr, "SAText clip=(%d,%d,%d,%d) vp=(%d,%d,%d,%d) scale=%g,%g pos=%g,%g str='%s'\n",
				cr.x, cr.y, cr.w, cr.h, vp.x, vp.y, vp.w, vp.h, sx, sy, position.x, position.y, dynamic_cast<ui::Text&>(str_to_draw).getString().toAnsiString().c_str());
		}
		dest_window.draw(str_to_draw);
		if(!text.clip_rect.empty())
			with_clip(dest_window, text_view, rectangle(), false);
	}
	dest_window.setView(scaled_view);
}

void rect_draw_some_item(ui::RenderTexture& src_render_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::BlendMode mode, ui::Color colour) {
	rect_draw_some_item(src_render_gworld.getTexture(), src_rect, targ_gworld, targ_rect, mode, colour);
	draw_stored_scale_aware_text(src_render_gworld, targ_gworld, targ_rect);
}

void draw_render_texture_at(ui::RenderTexture& src, ui::RenderTarget& dest, location offset) {
	// The destination is expected to be in identity/device space; the caller has
	// already switched to the device view.
	auto* win = dynamic_cast<ui::RenderWindow*>(&dest);
	ui::View saved_view = dest.getView();
	ui::View text_view = win ? win->getDeviceView() : dest.getDefaultView();
	dest.setView(text_view);
	float ratio = dest.getPixelRatio();
	ui::Sprite sprite(src.getTexture());
	sprite.setPosition(static_cast<float>(offset.x) * ratio, static_cast<float>(offset.y) * ratio);
	sprite.setScale(ratio, ratio);
	dest.draw(sprite);

	auto it = store_scale_aware_text.find(&src);
	if(it == store_scale_aware_text.end()) {
		dest.setView(saved_view);
		return;
	}
	double scale = get_ui_scale();
	for(const ScaleAwareText& stored : it->second) {
		ui::Text text = stored.text;
		ui::Vector2f pos = text.getPosition() * static_cast<float>(scale);
		pos += ui::Vector2f(static_cast<float>(offset.x), static_cast<float>(offset.y));
		pos *= ratio;
		round_vec(pos);
		text.setPosition(pos);
		if(ratio > 1.0f)
			text.setCharacterSize(static_cast<unsigned>(std::lround(text.getCharacterSize() * ratio)));
		if(!stored.clip_rect.empty()) {
			rectangle clip = stored.clip_rect;
			clip.top = static_cast<int>(clip.top * scale) + offset.y;
			clip.left = static_cast<int>(clip.left * scale) + offset.x;
			clip.bottom = static_cast<int>(clip.bottom * scale) + offset.y;
			clip.right = static_cast<int>(clip.right * scale) + offset.x;
			with_clip(dest, text_view, clip, true);
		}
		dest.draw(text);
		if(!stored.clip_rect.empty()) with_clip(dest, text_view, rectangle(), false);
	}
	dest.setView(saved_view);
}

void rect_draw_some_item(ui::RenderTexture& src_render_gworld,rectangle src_rect,const ui::Texture& mask_gworld,ui::RenderTarget& targ_gworld,rectangle targ_rect, ui::Color colour) {
	rect_draw_some_item(src_render_gworld.getTexture(), src_rect, mask_gworld, targ_gworld, targ_rect, colour);
	draw_stored_scale_aware_text(src_render_gworld, targ_gworld, targ_rect);
}

void setActiveRenderTarget(ui::RenderTarget& where) {
	const std::type_info& type = typeid(where);
	if(type == typeid(ui::RenderWindow&))
		dynamic_cast<ui::RenderWindow&>(where).setActive();
	else if(type == typeid(ui::RenderTexture&))
		dynamic_cast<ui::RenderTexture&>(where).setActive();
	else throw std::bad_cast();
}
