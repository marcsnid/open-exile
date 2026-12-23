//
//  layout.hpp
//  BoE
//
//  The HUD remake: one computed layout for the whole HUD, derived from the
//  window size. The map is full-bleed at a fixed 2x art zoom (the tile count
//  falls out of the window), and the panels are opaque overlays with fixed
//  logical sizes: the tabbed panel top-right (party / inventory / minimap),
//  the log beneath it, the action tray bottom-centre, and a status strip
//  top-centre. These are the default slots; panels stay draggable at runtime.
//
//  All values are window points (logical units), matching the HiDPI model:
//  layout, input and hit testing happen in logical units everywhere.
//

#ifndef BOE_GAME_HUD_LAYOUT
#define BOE_GAME_HUD_LAYOUT

#include "location.hpp"

struct cHudLayout {
	// The map draws at a fixed integer zoom; the visible tile count follows
	// the window. Tile art is 28x36 at 1x.
	static constexpr int MAP_ART_SCALE = 2;
	static constexpr int TILE_WIDTH = 28 * MAP_ART_SCALE;   // 56 logical px
	static constexpr int TILE_HEIGHT = 36 * MAP_ART_SCALE;  // 72 logical px

	// Panel metrics, in logical px, independent of window size. The right
	// column is flush to the window edge and splits the window height in
	// half: the tabbed panel on top, the log filling the bottom half. A
	// stat bar (food/gold/day) sits above the tab strip inside the panel.
	static constexpr int MARGIN = 0;
	static constexpr int GAP = 0;
	static constexpr int STAT_BAR_HEIGHT = 24;
	static constexpr int TAB_STRIP_HEIGHT = 36;
	static constexpr int TAB_PANEL_WIDTH = 384;
	static constexpr int TRAY_HEIGHT = 96;  // action buttons drawn at 2x
	static constexpr int STRIP_HEIGHT = 26;
	static constexpr int STRIP_WIDTH = 480;

	int window_w = 0, window_h = 0;
	rectangle map;        // full-bleed background; every panel draws over it
	rectangle tab_panel;  // default slot of the tabbed panel (per active tab)
	rectangle stat_bar;   // food/gold/day, above the tab strip
	rectangle tab_strip;  // its tab row (drag handle later)
	rectangle tab_content;// panel below the tab row
	rectangle log;        // beneath the tabbed panel
	rectangle tray;       // action bar, bottom-centre
	rectangle strip;      // active PC + statuses, top-centre

	static cHudLayout compute(int window_w, int window_h);

	// Visible map tiles, counting partially visible edge tiles (the map is
	// full-bleed, so the last column/row is usually clipped, not absent).
	int map_cols() const;
	int map_rows() const;
};

#endif
