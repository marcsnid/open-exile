//
//  tiling.cpp
//  BoE
//
//  Created by Celtic Minstrel on 17-04-14.
//
//

#include "tiling.hpp"

#include <unordered_map>
#include <ui/Graphics.hpp>
#include <ui/OpenGL.hpp>
#include "fileio/resmgr/res_image.hpp"
#include "gfx/render_image.hpp"
#include "gfx/render_shapes.hpp"

rectangle bg_rects[21];
tessel_ref_t bg[21];
tessel_ref_t bw_pats[6];

struct tessel_t {
	ui::RenderTexture* tessel;
	ui::Texture* img;
	rectangle srcRect;
};

bool operator==(const tessel_ref_t& a, const tessel_ref_t& b) {
	return a.key == b.key;
}

namespace std {
template<> struct hash<tessel_ref_t> {
	size_t operator()(tessel_ref_t key) const {
		return key.key;
	}
};
}

std::unordered_map<tessel_ref_t, tessel_t> tiling_reservoir;
static int tessel_index = 0;

tessel_ref_t prepareForTiling(ui::Texture& srcImg, rectangle srcRect) {
	tessel_ref_t ref = {tessel_index++};
	auto& entry = tiling_reservoir[ref];
	entry.img = &srcImg;
	entry.srcRect = srcRect;
	entry.tessel = new ui::RenderTexture;
	// Build the tessel's mirror directly from the source image on the CPU.
	// The old path rendered the crop on the GPU and read the pixels back,
	// which is unreliable on some backends and poisoned tessels with black
	// or stale content that was then tiled across dialogs.
	entry.tessel->mirrorFrom(srcImg, ui::IntRect{
		srcRect.left, srcRect.top, srcRect.width(), srcRect.height()});
	entry.tessel->setRepeated(true);
	return ref;
}

void tileImage(ui::RenderTarget& target, rectangle area, tessel_ref_t tessel, ui::BlendMode mode) {
	// First, set up a dictionary of all textures ever tiled.
	// The key type is a pair<Texture*,rectangle>.
	// The value type is a Texture.
	tessel_t& tesselInfo = tiling_reservoir[tessel];
	if(!tesselInfo.tessel) return;
	rectangle clipArea = area;
	area.left -= area.left % tesselInfo.srcRect.width();
	area.top -= area.top % tesselInfo.srcRect.height();
	area &= rectangle(target); // Make sure we don't draw out of bounds
	
	ui::RectangleShape tesselShape(ui::Vector2f(area.width(),area.height()));
	tesselShape.setTexture(&tesselInfo.tessel->getTexture());
	tesselShape.setTextureRect(area);
	tesselShape.setPosition(area.left, area.top);
	ui::RenderStates renderMode(mode);
	setActiveRenderTarget(target);
	clip_rect(target, clipArea);
	target.draw(tesselShape, renderMode);
	undo_clip(target);
}

void init_tiling() {
	static const location pat_offs[17] = {
		{0,3}, {1,1}, {2,1}, {2,0},
		{3,0}, {3,1}, {1,3}, {0,0},
		{0,2}, {1,2}, {0,1}, {2,2},
		{2,3}, {3,2}, {1,0}, {4,0}, {3,3}
	};
	static const int pat_i[17] = {
		2, 3, 4, 5, 6, 8, 9, 10,
		11,12,13,14,15,16,17,19,20
	};
	for(short i = 0; i < 17; i++){
		bg_rects[pat_i[i]] = {0,0,64,64};
		bg_rects[pat_i[i]].offset(64 * pat_offs[i].x,64 * pat_offs[i].y);
	}
	rectangle tmp_rect = bg_rects[19];
	tmp_rect.offset(0, 64);
	bg_rects[0] = bg_rects[1] = bg_rects[18] = bg_rects[7] = tmp_rect;
	bg_rects[0].right -= 32;
	bg_rects[0].bottom -= 32;
	bg_rects[1].left += 32;
	bg_rects[1].bottom -= 32;
	bg_rects[18].right -= 32;
	bg_rects[18].top += 32;
	bg_rects[7].left += 32;
	bg_rects[7].top += 32;
	
	rectangle bw_rect = {0,0,8,8};
	ui::Texture& bg_gworld = *ResMgr::graphics.get("pixpats");
	ui::Texture& bw_gworld = *ResMgr::graphics.get("bwpats");
	for(int i = 0; i < 21; i++) {
		if(i < 6) {
			bw_pats[i] = prepareForTiling(bw_gworld, bw_rect);
			bw_rect.offset(8,0);
		}
		bg[i] = prepareForTiling(bg_gworld, bg_rects[i]);
	}
	glFlush();
}
