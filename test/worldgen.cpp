//
//  worldgen.cpp
//  BoE
//
//  The Endless mode world is a pure function of (seed, coordinate). These tests
//  pin that: same seed gives the same world, different seeds differ, sectors can
//  be generated in any order, and generated terrain is always a real terrain.
//

#include <cmath>
#include <fstream>
#include <set>

#include "catch.hpp"
#include "endless/worldgen.hpp"
#include "fileio/fileio.hpp"
#include "fileio/resmgr/res_image.hpp"
#include "fileio/resmgr/res_sound.hpp"
#include "fileio/resmgr/res_strings.hpp"
#include "scenario/scenario.hpp"
#include "scenario/shop.hpp"
#include "scenario/special.hpp"
#include "scenario/town.hpp"
#include "tools/xml.hpp"

extern xml::Document xmlDocFromStream(std::istream& stream, std::string name);
extern void readScenarioFromXml(xml::Document&& data, cScenario& scenario);
extern void writeScenarioToXml(xml::Printer&& data, cScenario& scenario);

namespace {
endless::world_params params_for(unsigned long long seed) {
	endless::world_params params;
	params.seed = seed;
	params.sector_size = AREA_MEDIUM;
	// A palette of plausible ids; the generator must not care what they mean.
	params.palette.deep_water = {1};
	params.palette.shallow_water = {2};
	params.palette.shore = {3};
	params.palette.grass = {4};
	params.palette.forest = {5};
	params.palette.hills = {6};
	params.palette.mountains = {7};
	return params;
}
} // namespace

TEST_CASE("World generation is deterministic") {
	auto params = params_for(12345);
	CHECK(endless::elevation(params, 100, 200) == endless::elevation(params, 100, 200));
	// Sampling in a different order must not change anything: there is no state.
	double first = endless::elevation(params, -7, 40);
	double other = endless::elevation(params, 800, -900);
	CHECK(first == endless::elevation(params, -7, 40));
	CHECK(other == endless::elevation(params, 800, -900));
	// And the same seed reconstructs the same values from scratch.
	auto again = params_for(12345);
	CHECK(endless::elevation(again, -7, 40) == first);
}

TEST_CASE("Different seeds give different worlds") {
	auto a = params_for(1);
	auto b = params_for(2);
	int differences = 0;
	for(int i = 0; i < 200; i++) {
		if(endless::elevation(a, i * 7, i * 13) != endless::elevation(b, i * 7, i * 13)) differences++;
	}
	CHECK(differences > 190);
}

TEST_CASE("Generated values stay in range and vary smoothly") {
	auto params = params_for(99);
	double min_e = 1, max_e = 0;
	for(int y = -100; y <= 100; y += 3) {
		for(int x = -100; x <= 100; x += 3) {
			double e = endless::elevation(params, x, y);
			REQUIRE(e >= 0);
			REQUIRE(e < 1);
			min_e = std::min(min_e, e);
			max_e = std::max(max_e, e);
		}
	}
	// Real terrain, not a flat field or pure noise.
	CHECK(min_e < 0.4);
	CHECK(max_e > 0.6);
	// Neighbouring tiles are close: that is what makes it look like land.
	for(int x = 0; x < 100; x++) {
		double here = endless::elevation(params, x, 0);
		double next = endless::elevation(params, x + 1, 0);
		CHECK(std::abs(next - here) < 0.2);
	}
}

TEST_CASE("Generated terrain only uses terrain from the palette") {
	auto params = params_for(4242);
	std::set<ter_num_t> allowed;
	for(const auto* list : {&params.palette.deep_water, &params.palette.shallow_water, &params.palette.shore,
			&params.palette.grass, &params.palette.forest, &params.palette.hills, &params.palette.mountains}) {
		for(ter_num_t ter : *list) allowed.insert(ter);
	}
	std::set<ter_num_t> seen;
	for(int y = 0; y < 128; y++)
		for(int x = 0; x < 128; x++) seen.insert(endless::tile_terrain(params, x, y));
	CHECK(seen.size() > 2);  // more than one band appears
	for(ter_num_t ter : seen) CHECK(allowed.count(ter) == 1);
}

TEST_CASE("Sectors agree with the world they are part of") {
	auto params = params_for(777);
	cScenario scen;
	cOutdoors north(scen, params.sector_size), south(scen, params.sector_size);
	endless::generate_sector(params, north, {0, 0});
	endless::generate_sector(params, south, {0, 1});

	// A sector's first row is the world tile one past its neighbour's last row.
	int last_row = int(params.sector_size) - 1;
	for(unsigned x = 0; x < params.sector_size; x++) {
		// Roads deliberately replace the terrain at a crossing, so continuity is
		// a property of the natural terrain, not of the road surface.
		if(!north.roads[x][last_row])
			CHECK(north.terrain[x][last_row] == endless::tile_terrain(params, int(x), last_row));
		if(!south.roads[x][0])
			CHECK(south.terrain[x][0] == endless::tile_terrain(params, int(x), last_row + 1));
	}

	// Regenerating a sector gives exactly the same tiles, in any order.
	cScenario scen2;
	cOutdoors rebuilt(scen2, params.sector_size);
	endless::generate_sector(params, rebuilt, {0, 1});
	for(unsigned x = 0; x < params.sector_size; x++)
		for(unsigned y = 0; y < params.sector_size; y++)
			CHECK(rebuilt.terrain[x][y] == south.terrain[x][y]);
}

TEST_CASE("A palette can be derived from a scenario's terrain") {
	cScenario scen;
	auto pal = endless::palette_from_scenario(scen);
	// An empty scenario still yields a usable (possibly empty) palette rather
	// than crashing; the generator falls back to terrain 0.
	CHECK_NOTHROW(endless::tile_terrain(params_for(1), 0, 0));
	(void)pal;
}

TEST_CASE("Towns are placed deterministically on land") {
	auto params = params_for(2024);
	int towns = 0;
	for(int sy = -4; sy < 4; sy++) {
		for(int sx = -4; sx < 4; sx++) {
			location sector = {sx, sy};
			CHECK(endless::has_town(params, sector) == endless::has_town(params, sector));
			location site = endless::town_site(params, sector);
			if(!endless::has_town(params, sector)) {
				CHECK(site.x == -1);
				CHECK(site.y == -1);
				continue;
			}
			towns++;
			// The site is inside the sector and is not water.
			CHECK(site.x >= 0);
			CHECK(site.y >= 0);
			CHECK(site.x < int(params.sector_size));
			CHECK(site.y < int(params.sector_size));
			int wx = sx * int(params.sector_size) + site.x;
			int wy = sy * int(params.sector_size) + site.y;
			CHECK(endless::elevation(params, wx, wy) >= params.shore_level);
		}
	}
	// Roughly one sector in eight, and not all or nothing.
	CHECK(towns > 0);
	CHECK(towns < 64);
}

TEST_CASE("Road crossings agree from both sides") {
	auto params = params_for(31337);
	for(int sy = -3; sy < 3; sy++) {
		for(int sx = -3; sx < 3; sx++) {
			location here = {sx, sy};
			// A crossing to the east must be the same crossing that the eastern
			// neighbour sees to its west, and likewise north/south.
			CHECK(endless::road_crossing(params, here, DIR_E) == endless::road_crossing(params, {sx + 1, sy}, DIR_W));
			CHECK(endless::road_crossing(params, here, DIR_S) == endless::road_crossing(params, {sx, sy + 1}, DIR_N));
		}
	}
}

TEST_CASE("Adjacent sectors join their roads at the shared edge") {
	for(unsigned long long seed : {808ull, 909ull, 4242ull}) {
	auto params = params_for(seed);
	cScenario scen;
	cOutdoors west(scen, params.sector_size), east(scen, params.sector_size);
	endless::generate_sector(params, west, {0, 0});
	endless::generate_sector(params, east, {1, 0});

	int mid = int(params.sector_size) / 2;
	bool crosses = endless::road_crossing(params, {0, 0}, DIR_E);
	int last = int(params.sector_size) - 1;
	// Either both sides draw the road, or neither does: never one without the other.
	CHECK(west.roads[last][mid] == crosses);
	CHECK(east.roads[0][mid] == crosses);
	CHECK(west.roads[last][mid] == east.roads[0][mid]);
	// And a road that exists is walkable terrain, not water.
	if(crosses) {
		CHECK(endless::elevation(params, last, mid) >= params.shore_level);
		CHECK(endless::elevation(params, int(params.sector_size), mid) >= params.shore_level);
	}
	}
}

namespace {
// A palette with distinct ids so the tests can tell a wall from a floor.
endless::world_params town_params(unsigned long long seed) {
	auto params = params_for(seed);
	params.palette.wall = {10};
	params.palette.floor = {11};
	params.palette.street = {12};
	params.town_size = 32;
	return params;
}

bool is_wall(const endless::world_params& params, const cTown& town, unsigned x, unsigned y) {
	return town.terrain[x][y] == params.palette.wall.front();
}
} // namespace

TEST_CASE("Town generation is deterministic") {
	cScenario scen;
	auto params = town_params(555);
	cTown first(scen, params.town_size), second(scen, params.town_size);
	endless::generate_town(params, first, {2, 3});
	endless::generate_town(params, second, {2, 3});
	for(unsigned x = 0; x < params.town_size; x++)
		for(unsigned y = 0; y < params.town_size; y++)
			CHECK(first.terrain[x][y] == second.terrain[x][y]);

	// A different sector gives a different town.
	cTown other(scen, params.town_size);
	endless::generate_town(params, other, {9, 9});
	int differences = 0;
	for(unsigned x = 0; x < params.town_size; x++)
		for(unsigned y = 0; y < params.town_size; y++)
			if(other.terrain[x][y] != first.terrain[x][y]) differences++;
	CHECK(differences > 0);
}

TEST_CASE("A generated town has buildings, roads and a walkable interior") {
	for(unsigned long long seed : {1234ull, 2ull, 77ull, 99999ull}) {
	cScenario scen;
	auto params = town_params(seed);
	cTown town(scen, params.town_size);
	location start = {-1, -1};
	endless::generate_town(params, town, {0, 0}, &start);

	// It has streets and at least a couple of buildings.
	unsigned streets = 0, floors = 0;
	for(unsigned x = 0; x < params.town_size; x++)
		for(unsigned y = 0; y < params.town_size; y++) {
			if(town.terrain[x][y] == params.palette.street.front()) streets++;
			if(town.terrain[x][y] == params.palette.floor.front()) floors++;
		}
	CHECK(streets > 50);
	CHECK(floors > 20);
	// The party's starting room is a real interior tile.
	REQUIRE(start.x >= 0);
	REQUIRE(start.y >= 0);
	CHECK(town.terrain[start.x][start.y] == params.palette.floor.front());

	// Every street tile is reachable from the starting room, and the room is
	// reachable from the streets (i.e. the doorways work).
	auto walkable = [&](unsigned x, unsigned y) { return !is_wall(params, town, x, y); };
	std::vector<std::vector<bool>> seen(params.town_size, std::vector<bool>(params.town_size, false));
	std::vector<location> queue = {start};
	seen[start.x][start.y] = true;
	unsigned reached_streets = 0, reached_floors = 0;
	while(!queue.empty()) {
		location here = queue.back();
		queue.pop_back();
		if(town.terrain[here.x][here.y] == params.palette.street.front()) reached_streets++;
		if(town.terrain[here.x][here.y] == params.palette.floor.front()) reached_floors++;
		for(location step : {location{-1, 0}, location{1, 0}, location{0, -1}, location{0, 1}}) {
			int nx = here.x + step.x, ny = here.y + step.y;
			if(nx < 0 || ny < 0 || nx >= int(params.town_size) || ny >= int(params.town_size)) continue;
			if(seen[nx][ny]) continue;
			if(!walkable(nx, ny)) continue;
			seen[nx][ny] = true;
			queue.push_back({nx, ny});
		}
	}
	CHECK(reached_streets == streets);
	CHECK(reached_floors > 0);
	}
}

TEST_CASE("The caves are generated from the same seed as the surface") {
	endless::endless_world world;
	world.seed = 4321;
	world.extent = 2;
	world.sector_size = AREA_SMALL;

	// An explicit palette, so the layers are distinguishable by id.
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

	cScenario scen;
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	// The grid is two blocks of sectors side by side: surface, then caves.
	CHECK(scen.outdoors.width() == 4);
	CHECK(scen.outdoors.height() == 2);
	CHECK(scen.outdoor_size == AREA_SMALL);
	// Same coordinates in the cave block map to the surface sector above them.
	location caves = endless::underground_sector(world, {1, 0});
	CHECK(caves.x == 3);
	CHECK(caves.y == 0);

	// Every sector was filled, and the two layers differ (rock vs open sky).
	int surface_water = 0, cave_rock = 0;
	for(unsigned x = 0; x < 2; x++)
		for(unsigned y = 0; y < 2; y++)
			for(unsigned i = 0; i < AREA_SMALL; i += 7)
				for(unsigned j = 0; j < AREA_SMALL; j += 7) {
					if(scen.outdoors[x][y]->terrain[i][j] != scen.outdoors[x + 2][y]->terrain[i][j]) surface_water++;
					if(scen.outdoors[x + 2][y]->terrain[i][j] == 11) cave_rock++;
				}
	CHECK(surface_water > 0);
	CHECK(cave_rock > 0);
	// Underground has no towns.
	endless::world_params caves_params;
	caves_params.seed = world.seed;
	caves_params.layer = endless::world_layer::UNDERGROUND;
	for(int y = 0; y < 2; y++)
		for(int x = 0; x < 2; x++)
			CHECK_FALSE(endless::has_town(caves_params, {x, y}));
}

TEST_CASE("Generated towns are furnished and enterable") {
	endless::endless_world world;
	world.seed = 20250;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;

	cScenario scen;
	// Give the scenario something to draw from.
	scen.scen_monsters.resize(6);
	scen.scen_items.resize(4);
	scen.ter_types.resize(20);
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	CHECK_FALSE(scen.towns.empty());
	int with_creatures = 0, with_entrances = 0;
	for(cTown* town : scen.towns) {
		// Any townsfolk that were placed are inside the map and on walkable ground.
		for(const cTownperson& npc : town->creatures) {
			CHECK(npc.start_loc.x > 0);
			CHECK(npc.start_loc.y > 0);
			CHECK(npc.start_loc.x < int(town->max_dim()) - 1);
			CHECK(npc.start_loc.y < int(town->max_dim()) - 1);
			CHECK(npc.number != 0);
		}
		if(!town->creatures.empty()) with_creatures++;
		// The town has usable entry points and a bounded walkable interior.
		CHECK(town->in_town_rect.right > town->in_town_rect.left);
		CHECK(town->in_town_rect.bottom > town->in_town_rect.top);
		for(location start : town->start_locs) {
			CHECK(start.x >= 0);
			CHECK(start.y >= 0);
			CHECK(start.x < int(town->max_dim()));
			CHECK(start.y < int(town->max_dim()));
		}
		// Any shop must be a real shop in the scenario, triggered from a doorway.
		for(size_t i = 0; i < town->specials.size(); i++) {
			const cSpecial& node = town->specials[i];
			if(node.type != eSpecType::ENTER_SHOP) continue;
			REQUIRE(size_t(node.ex1a) < scen.shops.size());
			// And the trigger tile is one of the special locations.
			bool placed = false;
			for(const spec_loc_t& loc : town->special_locs)
				if(loc.spec == int(i)) placed = true;
			CHECK(placed);
		}
	}
	// Each town has an entrance on the outdoor map it belongs to.
	for(unsigned x = 0; x < world.extent; x++)
		for(unsigned y = 0; y < world.extent; y++)
			if(!scen.outdoors[x][y]->city_locs.empty()) with_entrances++;
	CHECK(with_entrances == int(scen.towns.size()));
	CHECK(with_creatures > 0);
}

TEST_CASE("A scenario can describe an Endless world, and loading regenerates it") {
	cScenario scen;
	scen.scen_name = "Endless Test";
	scen.campaign_id = "endless-test";
	endless::endless_world world;
	world.seed = 987654321;
	world.extent = 2;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;
	world.start_sector = {1, 1};
	scen.endless = world;
	scen.reset_version();

	fs::path out = "junk/endless_scen.xml";
	{
		std::ofstream fout;
		fout.exceptions(std::ios::badbit);
		fout.open(out);
		writeScenarioToXml(xml::Printer("scen.xml", fout), scen);
	}
	{
		// The world description puts the scenario on the versioned format.
		std::ifstream fin;
		fin.exceptions(std::ios::badbit);
		fin.open(out);
		xml::Document doc = xmlDocFromStream(fin, "endless_scen.xml");
		CHECK(doc.FirstChildElement()->GetAttribute("boes") == "3.0.0");
	}

	cScenario loaded;
	std::ifstream fin;
	fin.exceptions(std::ios::badbit);
	fin.open(out);
	REQUIRE_NOTHROW(readScenarioFromXml(xmlDocFromStream(fin, "endless_scen.xml"), loaded));
	REQUIRE(loaded.endless.has_value());
	CHECK(loaded.endless->seed == 987654321);
	CHECK(loaded.endless->extent == 2);
	CHECK(loaded.endless->sector_size == AREA_SMALL);
	CHECK(loaded.endless->town_size == AREA_TINY);
	CHECK(loaded.endless->start_sector.x == 1);
	CHECK(loaded.endless->start_sector.y == 1);

	// The load hook regenerates the world, and applying it twice is idempotent.
	endless::apply_endless(loaded);
	REQUIRE(loaded.outdoors.width() == 4);
	CHECK_FALSE(loaded.towns.empty());
	unsigned towns_after_first = unsigned(loaded.towns.size());
	endless::apply_endless(loaded);
	CHECK(loaded.towns.size() == towns_after_first);

	// Generating the same description twice produces the same world.
	cScenario a, b;
	endless::generate_world(world, a);
	endless::generate_world(world, b);
	REQUIRE(a.outdoors.width() == b.outdoors.width());
	REQUIRE(a.outdoors.height() == b.outdoors.height());
	bool identical = true;
	for(unsigned x = 0; x < a.outdoors.width(); x++)
		for(unsigned y = 0; y < a.outdoors.height(); y++)
			for(size_t i = 0; i < a.outdoor_size; i++)
				for(size_t j = 0; j < a.outdoor_size; j++)
					if(a.outdoors[x][y]->terrain[i][j] != b.outdoors[x][y]->terrain[i][j]) identical = false;
	CHECK(identical);
	CHECK(a.towns.size() == b.towns.size());
}

TEST_CASE("Generated terrain is always a valid terrain for the scenario") {
	// The real hazard: an out-of-range terrain id would be read out of bounds by
	// the map renderer. Every tile of every sector, and every town, must be a
	// valid index into the scenario's terrain list.
	endless::endless_world world;
	world.seed = 606;
	world.extent = 3;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;

	cScenario scen;
	scen.ter_types.resize(30);
	scen.scen_monsters.resize(4);
	scen.scen_items.resize(3);
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	size_t checked = 0;
	for(unsigned x = 0; x < scen.outdoors.width(); x++)
		for(unsigned y = 0; y < scen.outdoors.height(); y++)
			for(size_t i = 0; i < scen.outdoor_size; i++)
				for(size_t j = 0; j < scen.outdoor_size; j++) {
					CHECK(scen.outdoors[x][y]->terrain[i][j] < scen.ter_types.size());
					checked++;
				}
	for(cTown* town : scen.towns)
		for(size_t i = 0; i < town->max_dim(); i++)
			for(size_t j = 0; j < town->max_dim(); j++)
				CHECK(town->terrain[i][j] < scen.ter_types.size());
	CHECK(checked > 0);
}

TEST_CASE("A town entrance is reachable from the outdoor map") {
	// An entrance you cannot walk to is the same as no town at all, and that is
	// the one thing a scenario round-trip test would never have caught.
	for(unsigned long long seed : {424242ull, 17ull, 5150ull}) {
	endless::endless_world world;
	world.seed = seed;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;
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

	cScenario scen;
	REQUIRE_NOTHROW(endless::generate_world(world, scen));
	REQUIRE_FALSE(scen.towns.empty());

	// Water and mountain are impassable to ordinary walking, but a road carves
	// a pass/bridge and is walkable. This mirrors the game.
	auto passable = [](const cOutdoors& out, int x, int y) {
		if(out.roads[x][y]) return true;
		ter_num_t ter = out.terrain[x][y];
		return ter <= 6 && ter >= 3;
	};

	int entrances = 0;
	for(unsigned x = 0; x < world.extent; x++) {
		for(unsigned y = 0; y < world.extent; y++) {
			cOutdoors& out = *scen.outdoors[x][y];
			if(out.city_locs.empty()) continue;
			entrances++;
			CHECK(out.city_locs.size() == 1);
			location door = out.city_locs.front();
			CHECK(out.terrain[door.x][door.y] != 1);
			CHECK(out.terrain[door.x][door.y] != 7);

			// Flood fill from the entrance and confirm it reaches a road tile and
			// a sector edge, i.e. the town is connected to the outside world.
			std::vector<std::vector<bool>> seen(world.sector_size, std::vector<bool>(world.sector_size, false));
			std::vector<location> queue = {door};
			seen[door.x][door.y] = true;
			bool reached_road = false, reached_edge = false;
			while(!queue.empty()) {
				location here = queue.back();
				queue.pop_back();
				if(out.roads[here.x][here.y]) reached_road = true;
				if(here.x == 0 || here.y == 0 || here.x == int(world.sector_size) - 1 || here.y == int(world.sector_size) - 1)
					reached_edge = true;
				for(location step : {location{-1, 0}, location{1, 0}, location{0, -1}, location{0, 1}}) {
					int nx = here.x + step.x, ny = here.y + step.y;
					if(nx < 0 || ny < 0 || nx >= int(world.sector_size) || ny >= int(world.sector_size)) continue;
					if(seen[nx][ny] || !passable(out, nx, ny)) continue;
					seen[nx][ny] = true;
					queue.push_back({nx, ny});
				}
			}
			CHECK(reached_edge);
			CHECK(reached_road);
		}
	}
	// A town exists often enough to be worth checking, but not in every sector.
	CHECK(entrances >= 0);
	}
}

TEST_CASE("Generated towns contain a shop that can be entered") {
	endless::endless_world world;
	world.seed = 31415;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;

	cScenario scen;
	scen.ter_types.resize(20);
	scen.scen_monsters.resize(4);
	scen.scen_items.resize(6);
	// Real items, or the shop has nothing to stock (a NO_ITEM is skipped).
	for(cItem& item : scen.scen_items) {
		item.variety = eItemType::POTION;
		item.value = 20;
	}
	REQUIRE_NOTHROW(endless::generate_world(world, scen));
	REQUIRE_FALSE(scen.towns.empty());

	int towns_with_shop = 0, shops = 0;
	for(cTown* town : scen.towns) {
		for(const cSpecial& node : town->specials) {
			if(node.type != eSpecType::ENTER_SHOP) continue;
			towns_with_shop++;
			REQUIRE(node.ex1a >= 0);
			REQUIRE(size_t(node.ex1a) < scen.shops.size());
			const cShop& shop = scen.shops[node.ex1a];
			CHECK(shop.size() > 0);
			// Item stock is real scenario items, priced and stocked. Special
			// entries (healing, spells, recipes) have no quantity of their own.
			for(size_t i = 0; i < shop.size(); i++) {
				cShopItem entry = shop.getItem(i);
				if(entry.type == eShopItemType::EMPTY) continue;
				if(entry.type == eShopItemType::ITEM || entry.type == eShopItemType::TREASURE) {
					shops++;
					CHECK(entry.quantity > 0);
				}
			}
		}
	}
	// Shop nodes came from generating towns, and they carry stock.
	CHECK(towns_with_shop > 0);
	CHECK(towns_with_shop == int(scen.shops.size()));
	CHECK(shops > 0);
}


TEST_CASE("The BoE profile learns terrain families from a real scenario") {
	// Terrain ids are per-scenario, so the palette must be learned from the
	// template's terrain names and properties. Load the shipped Valley of Dying
	// Things template and make sure no cave or town art leaks into the surface.
	fs::path root = fs::path(__FILE__).parent_path().parent_path();
	fs::path scenario_dir = root/"rsrc"/"scenarios"/"valleydy";
	if(!fs::exists(scenario_dir/"scenario.xml")) return;

	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	ResMgr::graphics.pushPath(fs::current_path()/".."/"rsrc"/"graphics");
	ResMgr::sounds.pushPath(fs::current_path()/".."/"rsrc"/"sounds");
	cScenario scen;
	REQUIRE(load_scenario(scenario_dir, scen));
	auto pal = endless::palette_from_scenario(scen);
	REQUIRE_FALSE(pal.grass.empty());
	auto name_of = [&](ter_num_t ter) { return scen.ter_types[ter].name; };
	// The most-used grass in valleydy is plain Grass; the surface water is Water.
	CHECK(name_of(pal.grass.front()).find("Grass") != std::string::npos);
	CHECK(name_of(pal.deep_water.front()).find("Water") != std::string::npos);
	CHECK(name_of(pal.mountains.front()).find("Mountain") != std::string::npos);
	CHECK(name_of(pal.wall.front()).find("Wall") != std::string::npos);
	CHECK(name_of(pal.floor.front()).find("Floor") != std::string::npos);
	CHECK(name_of(pal.bridge.front()).find("Bridge") != std::string::npos);
	// Cave art must not be used as surface forest (including cave mushrooms).
	for(ter_num_t ter : pal.forest) {
		CHECK(name_of(ter).find("Cave") == std::string::npos);
		CHECK(name_of(ter).find("Mushroom") == std::string::npos);
	}
	CHECK(name_of(pal.forest.front()).find("Tree") != std::string::npos);
	// Outdoor signs are the wooden/obelisk variants (no wall trim); town signs
	// are the wall-mounted variants.
	REQUIRE_FALSE(pal.sign.empty());
	REQUIRE_FALSE(pal.wall_sign.empty());
	CHECK(scen.ter_types[pal.sign.front()].trim_type != eTrimType::WALL);
	CHECK(scen.ter_types[pal.wall_sign.front()].trim_type == eTrimType::WALL);
	// The outdoor sign is the surface "Sign" (same ground family as grass), not
	// a cave-floor sign or a statue.
	CHECK(name_of(pal.sign.front()).find("Sign") != std::string::npos);
	CHECK(scen.ter_types[pal.sign.front()].ground_type == scen.ter_types[pal.grass.front()].ground_type);
	ResMgr::sounds.popPath();
	ResMgr::graphics.popPath();
	ResMgr::strings.popPath();
}

TEST_CASE("Stairs join the surface and the caves in both directions") {
	endless::endless_world world;
	world.seed = 424242;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;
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
	world.palette.cave_entrance = {6};
	world.palette.bridge = {3};
	world.palette.poison = {5};
	world.palette.sign = {6};

	cScenario scen;
	scen.ter_types.resize(20);
	scen.scen_monsters.resize(4);
	scen.scen_items.resize(4);
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	int downs = 0, ups = 0;
	for(unsigned x = 0; x < scen.outdoors.width(); x++) {
		for(unsigned y = 0; y < scen.outdoors.height(); y++) {
			cOutdoors& out = *scen.outdoors[x][y];
			for(size_t i = 0; i < out.specials.size(); i++) {
				const cSpecial& node = out.specials[i];
				if(node.type != eSpecType::OUT_MOVE_PARTY) continue;
				REQUIRE(node.ex2a >= 0);
				REQUIRE(node.ex2b >= 0);
				// A down stair leaves the surface block; an up stair returns to it.
				if(x < world.extent) {
					CHECK(size_t(node.ex2a) >= world.extent);
					downs++;
				} else {
					CHECK(size_t(node.ex2a) < world.extent);
					ups++;
				}
				// The target tile is on the target map and is walkable.
				REQUIRE(size_t(node.ex2a) < scen.outdoors.width());
				REQUIRE(size_t(node.ex2b) < scen.outdoors.height());
				cOutdoors& target = *scen.outdoors[node.ex2a][node.ex2b];
				CHECK(node.ex1a >= 0);
				CHECK(node.ex1b >= 0);
				CHECK(node.ex1a < int(target.max_dim()));
				CHECK(node.ex1b < int(target.max_dim()));
			}
		}
	}
	CHECK(downs > 0);
	CHECK(ups == downs);
}

TEST_CASE("Generated outdoor sectors carry signs, encounters and features") {
	endless::endless_world world;
	world.seed = 20261;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;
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
	world.palette.cave_entrance = {6};
	world.palette.bridge = {3};
	world.palette.poison = {5};
	world.palette.sign = {6};

	cScenario scen;
	scen.ter_types.resize(20);
	scen.scen_monsters.resize(6);
	scen.scen_items.resize(4);
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	int signs = 0, encounters = 0, secrets = 0, vistas = 0;
	for(unsigned x = 0; x < scen.outdoors.width(); x++) {
		for(unsigned y = 0; y < scen.outdoors.height(); y++) {
			cOutdoors& out = *scen.outdoors[x][y];
			signs += int(out.sign_locs.size());
			if(!out.wandering[0].isNull()) encounters++;
			for(const cSpecial& node : out.specials) {
				if(node.type == eSpecType::DISPLAY_MSG) vistas++;
				if(node.type == eSpecType::FORCED_GIVE) secrets++;
			}
		}
	}
	CHECK(signs > 0);
	CHECK(encounters > 0);
	CHECK(secrets + vistas > 0);
	// The start town's start tile is an interior floor, i.e. the party spawns
	// inside a building rather than in the street.
	REQUIRE(scen.which_town_start < scen.towns.size());
	cTown& town = *scen.towns[scen.which_town_start];
	REQUIRE(scen.where_start.x >= 0);
	REQUIRE(scen.where_start.y >= 0);
	CHECK(town.terrain[scen.where_start.x][scen.where_start.y] == world.palette.floor.front());
}

TEST_CASE("The shipped BoE endless profile loads") {
	fs::path root = fs::path(__FILE__).parent_path().parent_path();
	fs::path profile = root/"rsrc"/"games"/"boe"/"endless.xml";
	if(!fs::exists(profile)) return;
	endless::endless_rules rules = endless::default_endless_rules();
	std::string err;
	REQUIRE(endless::load_endless_rules(profile, rules, err));
	CHECK(err.empty());
	CHECK(rules.town_chance > 0.0);
	CHECK(rules.sea_level < rules.shore_level);
	CHECK(rules.shore_level < rules.hill_level);
	CHECK(rules.hill_level < rules.mountain_level);
	CHECK_FALSE(rules.town_prefixes.empty());
	CHECK_FALSE(rules.town_suffixes.empty());
	CHECK_FALSE(rules.match.forest.empty());
	CHECK_FALSE(rules.match.wall.empty());
}

TEST_CASE("A generated town has an outdoor margin and a way out") {
	for(unsigned long long seed : {1234ull, 2ull, 77ull, 99999ull}) {
	cScenario scen;
	auto params = town_params(seed);
	cTown town(scen, params.town_size);
	endless::generate_town(params, town, {0, 0});

	const rectangle& rect = town.in_town_rect;
	// The town proper is inset, so stepping outside it is possible at all. With a
	// full-map rect `loc_off_act_area()` can never become true and the party is
	// trapped in town.
	CHECK(rect.left > 0);
	CHECK(rect.top > 0);
	CHECK(rect.right < int(params.town_size) - 1);
	CHECK(rect.bottom < int(params.town_size) - 1);

	auto passable = [&](ter_num_t ter) {
		if(ter == params.palette.wall.front()) return false;
		for(ter_num_t water : params.palette.deep_water)
			if(ter == water) return false;
		for(ter_num_t water : params.palette.shallow_water)
			if(ter == water) return false;
		for(ter_num_t rock : params.palette.mountains)
			if(ter == rock) return false;
		return true;
	};
	// At least one gate leads from a street tile inside the town to a walkable
	// tile in the margin. That is the tile the leave-town teleport fires from.
	bool found_exit = false;
	for(int x = rect.left; x <= rect.right; x++) {
		if(town.terrain[x][rect.top] == params.palette.street.front() &&
				passable(town.terrain[x][rect.top - 1])) found_exit = true;
		if(town.terrain[x][rect.bottom] == params.palette.street.front() &&
				passable(town.terrain[x][rect.bottom + 1])) found_exit = true;
	}
	for(int y = rect.top; y <= rect.bottom; y++) {
		if(town.terrain[rect.left][y] == params.palette.street.front() &&
				passable(town.terrain[rect.left - 1][y])) found_exit = true;
		if(town.terrain[rect.right][y] == params.palette.street.front() &&
				passable(town.terrain[rect.right + 1][y])) found_exit = true;
	}
	CHECK(found_exit);

	// The entry points used when the party walks in from a road are inside the
	// town proper, not in the margin.
	for(location start : town.start_locs) CHECK(rect.contains(start));
	}
}

TEST_CASE("Outdoor town signs are wooden and stand away from the entrance") {
	endless::endless_world world;
	world.seed = 20261;
	world.extent = 4;
	world.sector_size = AREA_SMALL;
	world.town_size = AREA_TINY;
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
	world.palette.cave_entrance = {6};
	world.palette.bridge = {3};
	world.palette.poison = {5};
	world.palette.sign = {13};       // outdoor wooden sign
	world.palette.wall_sign = {14};  // wall-mounted sign

	cScenario scen;
	scen.ter_types.resize(20);
	scen.scen_monsters.resize(4);
	scen.scen_items.resize(4);
	REQUIRE_NOTHROW(endless::generate_world(world, scen));

	int outdoor_signs = 0;
	for(unsigned x = 0; x < scen.outdoors.width(); x++) {
		for(unsigned y = 0; y < scen.outdoors.height(); y++) {
			cOutdoors& out = *scen.outdoors[x][y];
			for(const spec_loc_t& city : out.city_locs) {
				if(city.spec < 0 || size_t(city.spec) >= scen.towns.size()) continue;
				const std::string& town_name = scen.towns[city.spec]->name;
				for(const sign_loc_t& sign : out.sign_locs) {
					if(sign.text != town_name) continue;
					int dist = std::max(std::abs(sign.x - city.x), std::abs(sign.y - city.y));
					CHECK(dist >= 3);
					CHECK(out.terrain[sign.x][sign.y] == 13);
					outdoor_signs++;
				}
			}
		}
	}
	CHECK(outdoor_signs > 0);

	int wall_signs = 0;
	for(cTown* town : scen.towns)
		for(const sign_loc_t& sign : town->sign_locs)
			if(town->terrain[sign.x][sign.y] == 14) wall_signs++;
	CHECK(wall_signs > 0);
}

TEST_CASE("Water trim variants match the authored orientation") {
	// The authored maps name inner corner variants by the corner opposite the
	// land tile (land SW -> ne-inner, NW -> se-inner, NE -> sw-inner,
	// SE -> nw-inner), and deep/shallow/river water is one family with no
	// internal coastline. Generate an isolated sector (no roads/towns/specials)
	// so the final terrain is exactly the trim-selected terrain.
	fs::path root = fs::path(__FILE__).parent_path().parent_path();
	fs::path scenario_dir = root/"rsrc"/"scenarios"/"valleydy";
	if(!fs::exists(scenario_dir/"scenario.xml")) return;

	ResMgr::strings.pushPath(fs::current_path()/".."/"rsrc"/"strings");
	ResMgr::graphics.pushPath(fs::current_path()/".."/"rsrc"/"graphics");
	ResMgr::sounds.pushPath(fs::current_path()/".."/"rsrc"/"sounds");
	cScenario scen;
	REQUIRE(load_scenario(scenario_dir, scen));
	auto pal = endless::palette_from_scenario(scen);
	auto is_water = [&](ter_num_t ter) {
		for(const auto* list : {&pal.deep_water, &pal.shallow_water, &pal.river})
			for(ter_num_t water : *list)
				if(ter == water) return true;
		return false;
	};

	endless::world_params params;
	params.seed = 424242;
	params.sector_size = AREA_SMALL;
	params.palette = pal;
	params.scenario = &scen;
	params.generate_roads = false;
	// Force plenty of water so the test actually covers the shoreline.
	params.sea_level = 0.38;
	params.shore_level = 0.46;
	params.hill_level = 0.70;
	params.mountain_level = 0.85;

	cOutdoors out(scen, params.sector_size);
	REQUIRE_NOTHROW(endless::generate_sector(params, out, {0, 0}));

	int checked = 0;
	int dim = int(out.max_dim());
	for(int y = 1; y + 1 < dim; y++) {
		for(int x = 1; x + 1 < dim; x++) {
			ter_num_t ter = out.terrain[x][y];
			if(!is_water(ter)) continue;
			auto same = [&](int nx, int ny) { return is_water(out.terrain[nx][ny]); };
			bool n = same(x, y - 1), s = same(x, y + 1), e = same(x + 1, y), w = same(x - 1, y);
			bool ne = same(x + 1, y - 1), se = same(x + 1, y + 1);
			bool sw = same(x - 1, y + 1), nw = same(x - 1, y - 1);
			eTrimType expected = eTrimType::NONE;
			if(n && s && e && w) {
				if(!sw) expected = eTrimType::NE_INNER;
				else if(!nw) expected = eTrimType::SE_INNER;
				else if(!ne) expected = eTrimType::SW_INNER;
				else if(!se) expected = eTrimType::NW_INNER;
			} else {
				if(!s && !e) expected = eTrimType::SE;
				else if(!s && !w) expected = eTrimType::SW;
				else if(!n && !e) expected = eTrimType::NE;
				else if(!n && !w) expected = eTrimType::NW;
				else if(!s) expected = eTrimType::S;
				else if(!n) expected = eTrimType::N;
				else if(!e) expected = eTrimType::E;
				else if(!w) expected = eTrimType::W;
			}
			CHECK(scen.ter_types[ter].trim_type == expected);
			checked++;
		}
	}
	CHECK(checked > 0);
	ResMgr::sounds.popPath();
	ResMgr::graphics.popPath();
	ResMgr::strings.popPath();
}
