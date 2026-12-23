//
//  layout.cpp
//  BoE
//
//  The default HUD slots, computed from the window size. Pure math, no
//  rendering: the draw code and the event routing both read these rects.
//
//  Geometry rules baked in here:
//   - The map is full-bleed; panels float over it as opaque overlays.
//   - The right column (tabbed panel + log) is anchored to the top-right.
//   - The tray band is reserved across the full width below the column, so
//     column and tray can never share a row.
//   - The strip is centred and sized to clear the right column at every
//     window at least 1280 points wide (the supported minimum).
//

#include "layout.hpp"

#include <algorithm>

cHudLayout cHudLayout::compute(int window_w, int window_h) {
	cHudLayout lay;
	lay.window_w = window_w;
	lay.window_h = window_h;

	lay.map = rectangle(0, 0, window_h, window_w);

	int col_left = window_w - MARGIN - TAB_PANEL_WIDTH;

	int strip_left = (window_w - STRIP_WIDTH) / 2;
	lay.strip = rectangle(MARGIN, strip_left, MARGIN + STRIP_HEIGHT, strip_left + STRIP_WIDTH);

	// The right column spans the full window height: the tabbed panel fills
	// the top half, the log the bottom half. Flush, no gaps, no margins.
	// The stat bar (food/gold/day) sits above the tab strip.
	int col_top = 0;
	int col_bottom = window_h;
	int split = col_top + (col_bottom - col_top) / 2;
	lay.tab_panel = rectangle(col_top, col_left, split, col_left + TAB_PANEL_WIDTH);
	lay.stat_bar = rectangle(col_top, col_left, col_top + STAT_BAR_HEIGHT, col_left + TAB_PANEL_WIDTH);
	lay.tab_strip = rectangle(col_top + STAT_BAR_HEIGHT, col_left,
		col_top + STAT_BAR_HEIGHT + TAB_STRIP_HEIGHT, col_left + TAB_PANEL_WIDTH);
	lay.tab_content = rectangle(col_top + STAT_BAR_HEIGHT + TAB_STRIP_HEIGHT, col_left,
		split, col_left + TAB_PANEL_WIDTH);
	lay.log = rectangle(split, col_left, col_bottom, col_left + TAB_PANEL_WIDTH);

	// The tray spans the full map area left of the right column. Its button
	// group always uses the combat-sized slots and is left-aligned, so modes
	// with fewer actions leave unused space at the right rather than resizing
	// the bar.
	lay.tray = rectangle(window_h - MARGIN - TRAY_HEIGHT, 0, window_h - MARGIN, col_left);

	return lay;
}

int cHudLayout::map_cols() const {
	return (window_w + TILE_WIDTH - 1) / TILE_WIDTH;
}

int cHudLayout::map_rows() const {
	return (window_h + TILE_HEIGHT - 1) / TILE_HEIGHT;
}
