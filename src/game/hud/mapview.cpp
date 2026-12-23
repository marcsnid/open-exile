//
//  mapview.cpp
//  BoE
//
//  See mapview.hpp for the geometry. refresh_map_view() derives the drawn
//  tile count from the window (fixed 2x art zoom: bigger window, more map)
//  and picks the blit source crop that centres the party tile.
//

#include "mapview.hpp"
#include "layout.hpp"

static map_view_t current_map_view;

rectangle map_view_t::tex_rect() const {
	return {0, 0, tex_h(), tex_w()};
}

rectangle map_view_t::visible_tex_rect() const {
	// The window shows exactly half the window size in 1x texture px.
	return {src_y, src_x, src_y + window_h / 2, src_x + window_w / 2};
}

const map_view_t& map_view() {
	return current_map_view;
}

void refresh_map_view(int window_w, int window_h) {
	map_view_t mv;
	mv.window_w = window_w;
	mv.window_h = window_h;
	// Tiles at 2x: one more than needed so the source crop always has
	// something to crop (edges clip; the map is full-bleed, never banded).
	mv.cols = cHudLayout::compute(window_w, window_h).map_cols() + 1;
	mv.rows = cHudLayout::compute(window_w, window_h).map_rows() + 1;
	mv.center_col = mv.cols / 2;
	mv.center_row = mv.rows / 2;
	// The party tile centre (13 + 28*C + 14 texture px) must land on the
	// window centre under the 2x blit: 2*(party_px - src) == window/2.
	mv.src_x = MAP_BORDER + MAP_TILE_PX_W * mv.center_col + MAP_TILE_PX_W / 2 - window_w / 4;
	mv.src_y = MAP_BORDER + MAP_TILE_PX_H * mv.center_row + MAP_TILE_PX_H / 2 - window_h / 4;
	current_map_view = mv;
}
