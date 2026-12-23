//
//  worldgen_preview.cpp
//  BoE
//
//  Renders a sample Endless world and town to PNG so the generator can be looked
//  at without a playable mode. Off by default: set BOE_ENDLESS_PREVIEW=1 to write
//  /tmp/endless-surface.png, /tmp/endless-caves.png and /tmp/endless-town.png.
//
#include <SDL3/SDL.h>
#include <cstdlib>
#include <SDL3_image/SDL_image.h>
#include "catch.hpp"
#include "endless/worldgen.hpp"
#include "scenario/scenario.hpp"
#include "scenario/town.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "fileio/resmgr/res_sound.hpp"
#include "fileio/resmgr/res_strings.hpp"

namespace {
struct canvas {
	SDL_Surface* surf;
	canvas(int w, int h) : surf(SDL_CreateSurface(w, h, SDL_PIXELFORMAT_RGBA32)) {}
	~canvas() { SDL_DestroySurface(surf); }
	void px(int x, int y, Uint8 r, Uint8 g, Uint8 b) {
		if(x < 0 || y < 0 || x >= surf->w || y >= surf->h) return;
		Uint8* row = static_cast<Uint8*>(surf->pixels) + y * surf->pitch;
		// RGBA32 is a native-order format: on little-endian the bytes are B,G,R,A.
		row[x * 4 + 0] = b; row[x * 4 + 1] = g; row[x * 4 + 2] = r; row[x * 4 + 3] = 255;
	}
	void save(const char* path) { IMG_SavePNG(surf, path); }
};

void colour_of(ter_num_t ter, Uint8& r, Uint8& g, Uint8& b) {
	switch(ter) {
		case 1: r = 24; g = 48; b = 120; break;    // deep water
		case 2: r = 48; g = 96; b = 176; break;    // shallow water
		case 3: r = 208; g = 196; b = 136; break;  // shore
		case 4: r = 84; g = 148; b = 76; break;    // grass
		case 5: r = 32; g = 92; b = 44; break;     // forest
		case 6: r = 136; g = 120; b = 88; break;   // hills
		case 7: r = 150; g = 150; b = 158; break;  // mountains
		case 11: r = 56; g = 56; b = 60; break;    // cave rock
		case 12: r = 116; g = 96; b = 76; break;   // cavern floor
		case 8: r = 92; g = 74; b = 60; break;     // town wall
		case 9: r = 176; g = 152; b = 118; break;  // town floor
		default: r = 168; g = 148; b = 120; break; // town street
	}
}

endless::endless_world make_world(unsigned long long seed, unsigned extent, unsigned sector, unsigned town) {
	endless::endless_world world;
	world.seed = seed;
	world.extent = extent;
	world.sector_size = sector;
	world.town_size = town;
	world.palette.deep_water = {1};
	world.palette.shallow_water = {2};
	world.palette.shore = {3};
	world.palette.grass = {4};
	world.palette.forest = {5};
	world.palette.hills = {6};
	world.palette.mountains = {7};
	world.palette.wall = {8};
	world.palette.floor = {9};
	world.palette.street = {10};
	world.palette.rock = {11};
	world.palette.cavern = {12};
	return world;
}
} // namespace

TEST_CASE("Endless preview images") {
	if(!std::getenv("BOE_ENDLESS_PREVIEW")) return;
	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	ResMgr::graphics.pushPath(fs::current_path()/".."/"rsrc"/"graphics");
	ResMgr::sounds.pushPath(fs::current_path()/".."/"rsrc"/"sounds");
	const unsigned extent = 4, sector = 48;
	auto world = make_world(20261, extent, sector, 32);

	cScenario scen;
	scen.ter_types.resize(20);
	scen.scen_monsters.resize(4);
	scen.scen_items.resize(4);
	for(cItem& item : scen.scen_items) { item.variety = eItemType::POTION; item.value = 25; }
	endless::generate_world(world, scen);

	// The surface grid, one pixel per tile, roads overlaid, town entrances marked.
	int w = int(extent * sector), h = int(extent * sector);
	canvas surf(w, h);
	for(unsigned sx = 0; sx < extent; sx++) {
		for(unsigned sy = 0; sy < extent; sy++) {
			cOutdoors& out = *scen.outdoors[sx][sy];
			for(unsigned x = 0; x < sector; x++) {
				for(unsigned y = 0; y < sector; y++) {
					Uint8 r, g, b;
					colour_of(out.terrain[x][y], r, g, b);
					if(out.roads[x][y]) { r = 240; g = 228; b = 200; }
					surf.px(int(sx * sector + x), int(sy * sector + y), r, g, b);
				}
			}
			for(const spec_loc_t& loc : out.city_locs) {
				for(int dx = -1; dx <= 1; dx++)
					for(int dy = -1; dy <= 1; dy++)
						surf.px(int(sx * sector + loc.x + dx), int(sy * sector + loc.y + dy), 220, 40, 40);
			}
		}
	}
	surf.save("/tmp/endless-surface.png");

	// The caves block of the same grid, for comparison.
	canvas caves(w, h);
	for(unsigned sx = 0; sx < extent; sx++) {
		for(unsigned sy = 0; sy < extent; sy++) {
			cOutdoors& out = *scen.outdoors[sx + extent][sy];
			for(unsigned x = 0; x < sector; x++) {
				for(unsigned y = 0; y < sector; y++) {
					Uint8 r, g, b;
					colour_of(out.terrain[x][y], r, g, b);
					caves.px(int(sx * sector + x), int(sy * sector + y), r, g, b);
				}
			}
		}
	}
	caves.save("/tmp/endless-caves.png");

	// One generated town, one pixel per tile.
	REQUIRE_FALSE(scen.towns.empty());
	cTown& town = *scen.towns.front();
	unsigned dim = unsigned(town.max_dim());
	canvas town_surf{int(dim), int(dim)};
	for(unsigned x = 0; x < dim; x++)
		for(unsigned y = 0; y < dim; y++) {
			Uint8 r, g, b;
			colour_of(town.terrain[x][y], r, g, b);
			town_surf.px(int(x), int(y), r, g, b);
		}
	for(const spec_loc_t& loc : town.special_locs) town_surf.px(loc.x, loc.y, 220, 40, 40);
	for(const cTownperson& npc : town.creatures) town_surf.px(npc.start_loc.x, npc.start_loc.y, 40, 120, 220);
	for(const cTown::cItem& item : town.preset_items) town_surf.px(item.loc.x, item.loc.y, 250, 200, 40);
	town_surf.save("/tmp/endless-town.png");
	ResMgr::sounds.popPath();
	ResMgr::graphics.popPath();
	ResMgr::strings.popPath();
	CHECK(true);
}
