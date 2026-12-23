//
//  mapview.hpp
//  BoE
//
//  Geometry of the full-window map view (the UI remake, phase 1).
//
//  The map texture still holds 1x art exactly like the old terscreen: tiles
//  are drawn at the 13px origin with a 28x36 pitch, and all the old
//  texture-space formulas keep working. What changed is the size (window
//  derived) and the blit: the texture is scaled by exactly 2x into the
//  window, with the source crop chosen so the tile at `center` lands
//  pixel-centred and the map is full-bleed (edge tiles clip, no bands).
//
//  Texture space: tile (q,r) spans px {13 + 36r, 13 + 28q} .. +{36,28}.
//  World: tile (q,r) is world loc center + (q - center_col, r - center_row).
//  Screen: window px = 2 * (texture px - src), i.e. exactly 2x, full-bleed.
//
//  Everything here is logical units (window points), per the HiDPI model.
//

#ifndef BOE_GAME_HUD_MAPVIEW
#define BOE_GAME_HUD_MAPVIEW

#include "location.hpp"

// The current map view. Recomputed by refresh_map_view() when the window
// size changes (and once at startup, before the first draw).
struct map_view_t;
const map_view_t& map_view();
void refresh_map_view(int window_w, int window_h);

// Upper bound for the view arrays (8K is 138x60 tiles at 2x).
const int MAP_VIEW_MAX = 160;

// Tile dimensions at 1x, in the map texture.
const int MAP_TILE_PX_W = 28;
const int MAP_TILE_PX_H = 36;
// The texture-space border the tile formulas are written against.
const int MAP_BORDER = 13;

struct map_view_t {
	int window_w = 0, window_h = 0;
	int cols = 0, rows = 0;            // tiles drawn into the texture
	int center_col = 0, center_row = 0;// texture tile index of world `center`
	int src_x = 0, src_y = 0;          // blit source crop origin (texture px)

	rectangle tex_rect() const;        // the whole map texture
	rectangle visible_tex_rect() const;// texture px shown in the window
	int tex_w() const { return cols * MAP_TILE_PX_W + 2 * MAP_BORDER; }
	int tex_h() const { return rows * MAP_TILE_PX_H + 2 * MAP_BORDER; }

	location tex_to_screen(location tex) const {
		return {2 * (tex.x - src_x), 2 * (tex.y - src_y)};
	}
	rectangle tex_to_screen(rectangle tex) const {
		location ul = tex_to_screen(tex.topLeft());
		location br = tex_to_screen(tex.bottomRight());
		return {ul.y, ul.x, br.y, br.x};
	}
	int screen_to_tex_x(int wx) const { return wx / 2 + src_x; }
	int screen_to_tex_y(int wy) const { return wy / 2 + src_y; }

	// World loc of texture tile (q, r); q in [0,cols), r in [0,rows).
	location tile_to_world(location tile, location center) const {
		return {center.x + tile.x - center_col, center.y + tile.y - center_row};
	}
	// Texture tile containing a window point, or -1 when off the map.
	int screen_to_tile_x(int wx) const {
		int tex_x = screen_to_tex_x(wx);
		int q = (tex_x - MAP_BORDER) / MAP_TILE_PX_W;
		return (q >= 0 && q < cols) ? q : -1;
	}
	int screen_to_tile_y(int wy) const {
		int tex_y = screen_to_tex_y(wy);
		int r = (tex_y - MAP_BORDER) / MAP_TILE_PX_H;
		return (r >= 0 && r < rows) ? r : -1;
	}
	// Is a world loc (offset from `center`) within the drawn view?
	static bool offset_on_view(int dx, int dy) {
		const map_view_t& mv = map_view();
		int q = dx + mv.center_col, r = dy + mv.center_row;
		return q >= 0 && q < mv.cols && r >= 0 && r < mv.rows;
	}

	// The old 9x9 view (the ±4 action area) in new window px. Camera
	// recentring during missile animations keys off this rect so that
	// behaviour is unchanged from the fixed-view build.
	rectangle action_screen_rect() const {
		rectangle tex {
			MAP_BORDER + MAP_TILE_PX_H * (center_row - 4),
			MAP_BORDER + MAP_TILE_PX_W * (center_col - 4),
			MAP_BORDER + MAP_TILE_PX_H * (center_row + 5),
			MAP_BORDER + MAP_TILE_PX_W * (center_col + 5)
		};
		return tex_to_screen(tex);
	}
};


#endif
