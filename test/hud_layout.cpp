//
//  hud_layout.cpp
//  BoE
//
//  The HUD layout is pure math, so these tests pin it: the default slots at
//  the sizes that matter (720p floor, Steam Deck, Retina, TV, 4K, ultrawide,
//  tall) and the invariants that keep it honest — everything inside the
//  window, panels never overlapping each other, tile counts growing with the
//  window, and the right column splitting the window height in half (panel
//  on top, log below), flush with no gaps.
//
//  Remember: rectangle is (top, left, bottom, right).
//

#include "catch.hpp"
#include "location.hpp"
#include "game/hud/layout.hpp"

static bool overlaps(rectangle a, rectangle b) {
	rectangle isect = a;
	isect &= b;
	// Edge-sharing (zero-height/zero-width intersections) is not overlap.
	return isect.width() > 0 && isect.height() > 0;
}

TEST_CASE("HUD layout defaults at the 720p floor") {
	cHudLayout lay = cHudLayout::compute(1280, 720);

	CHECK(lay.map.top == 0);
	CHECK(lay.map.left == 0);
	CHECK(lay.map.bottom == 720);
	CHECK(lay.map.right == 1280);

	// The right column: panel = top half, log = bottom half, flush. The
	// stat bar (food/gold/day) sits above the tab strip.
	CHECK(lay.tab_panel.top == 0);
	CHECK(lay.tab_panel.left == 896);
	CHECK(lay.tab_panel.bottom == 360);
	CHECK(lay.tab_panel.right == 1280);

	CHECK(lay.stat_bar.top == 0);
	CHECK(lay.stat_bar.bottom == 24);

	CHECK(lay.tab_strip.top == 24);
	CHECK(lay.tab_strip.bottom == 60);

	CHECK(lay.tab_content.top == 60);
	CHECK(lay.tab_content.bottom == 360);

	CHECK(lay.log.top == 360);
	CHECK(lay.log.bottom == 720);

	CHECK(lay.tray.top == 624);
	CHECK(lay.tray.left == 0);
	CHECK(lay.tray.bottom == 720);
	CHECK(lay.tray.right == 896);

	CHECK(lay.strip.top == 0);
	CHECK(lay.strip.left == 400);
	CHECK(lay.strip.bottom == 26);
	CHECK(lay.strip.right == 880);

	CHECK(lay.map_cols() == 23);  // 1280 / 56 = 22.86, edge tile clipped
	CHECK(lay.map_rows() == 10);  // 720 / 72 exact
}

TEST_CASE("HUD layout column halves the window at every size") {
	int sizes[][2] = {{1280, 720}, {1280, 800}, {1512, 982}, {1920, 1080}, {3440, 1440}, {3840, 2160}};
	for(auto& sz : sizes) {
		INFO("window " << sz[0] << "x" << sz[1]);
		cHudLayout lay = cHudLayout::compute(sz[0], sz[1]);
		// Panel = top half, log = bottom half, sharing the split line.
		CHECK(lay.tab_panel.top == 0);
		CHECK(lay.tab_panel.bottom == sz[1] / 2);
		CHECK(lay.stat_bar.top == 0);
		CHECK(lay.stat_bar.bottom == 24);
		CHECK(lay.tab_strip.top == 24);
		CHECK(lay.log.top == sz[1] / 2);
		CHECK(lay.log.bottom == sz[1]);
		// Flush to the right edge, fixed width.
		CHECK(lay.tab_panel.right == sz[0]);
		CHECK(lay.tab_panel.left == sz[0] - cHudLayout::TAB_PANEL_WIDTH);
	}
}

TEST_CASE("HUD layout at 4K") {
	cHudLayout lay = cHudLayout::compute(3840, 2160);

	CHECK(lay.map_cols() == 69);  // 3840 / 56 = 68.6, edge clipped
	CHECK(lay.map_rows() == 30);  // exact

	// Centred elements follow the centre of the window.
	CHECK(lay.tray.centre().x == (3840 - cHudLayout::TAB_PANEL_WIDTH) / 2);
	CHECK(lay.strip.centre().x == 1920);
	CHECK(lay.tab_panel.right == 3840);
}

TEST_CASE("HUD layout stays sane at unusual aspect ratios") {
	int widths[] = {3440, 1280, 1920};
	int heights[] = {1440, 1600, 1080};
	for(int w : widths) {
		for(int h : heights) {
			INFO("window " << w << "x" << h);
			cHudLayout lay = cHudLayout::compute(w, h);

			// Every slot is inside the window.
			CHECK(lay.tab_panel.right <= w);
			CHECK(lay.tab_panel.bottom <= h);
			CHECK(lay.log.right <= w);
			CHECK(lay.log.bottom <= h);
			CHECK(lay.tray.right <= w);
			CHECK(lay.tray.bottom <= h);
			CHECK(lay.strip.right <= w);
			CHECK(lay.strip.bottom <= h);

			// Map tiles: always at least a screenful, and full-bleed
			// (enough tiles to cover the window, edges clipped not banded).
			CHECK(lay.map_cols() * cHudLayout::TILE_WIDTH >= w);
			CHECK(lay.map_rows() * cHudLayout::TILE_HEIGHT >= h);
		}
	}
}

TEST_CASE("HUD layout default slots never overlap") {
	int sizes[] = {720, 800, 982, 1080, 1440, 1600, 2160};
	int widths[] = {1280, 1512, 1920, 3440, 3840};
	for(int h : sizes) {
		for(int w : widths) {
			INFO("window " << w << "x" << h);
			cHudLayout lay = cHudLayout::compute(w, h);
			// The map is the background and overlaps everything by design;
			// the panels meet at the split line but never overlap.
			CHECK_FALSE(overlaps(lay.tab_panel, lay.log));
			CHECK_FALSE(overlaps(lay.tab_panel, lay.tray));
			CHECK_FALSE(overlaps(lay.tab_panel, lay.strip));
			CHECK_FALSE(overlaps(lay.log, lay.tray));
			CHECK_FALSE(overlaps(lay.log, lay.strip));
			CHECK_FALSE(overlaps(lay.tray, lay.strip));
		}
	}
}

TEST_CASE("HUD layout tile counts grow with the window") {
	cHudLayout small = cHudLayout::compute(1280, 720);
	cHudLayout big = cHudLayout::compute(3840, 2160);
	CHECK(big.map_cols() > small.map_cols());
	CHECK(big.map_rows() > small.map_rows());

	// Fixed zoom: the pitch never changes with the window.
	CHECK(cHudLayout::TILE_WIDTH == 56);
	CHECK(cHudLayout::TILE_HEIGHT == 72);
}
