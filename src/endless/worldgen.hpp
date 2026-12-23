//
//  worldgen.hpp
//  BoE
//
//  Deterministic world generation for "Endless" mode.
//
//  The world is a function of (seed, world coordinate): no state is carried
//  between tiles, so the same seed always produces the same world, any sector can
//  be regenerated on demand, and nothing needs to be stored until the player
//  changes it. That is what makes an endless map possible on top of the existing
//  scenario structures.
//
//  Everything that makes the result look like *this* game rather than another one
//  lives in endless_rules: the terrain bands, the river/poison/town densities,
//  the town layout style and the names. A game profile may ship
//  games/<id>/endless.xml; a scenario may pin a palette. The generator itself has
//  no BoE-specific constants.
//

#ifndef BOE_ENDLESS_WORLDGEN_HPP
#define BOE_ENDLESS_WORLDGEN_HPP

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "location.hpp"
#include "scenario/outdoors.hpp"

class cScenario;
class cTown;

namespace endless {

/// Terrain ids the generator draws from. Any list may be empty; the generator
/// falls back to whatever is available, and finally to terrain 0.
struct terrain_palette {
	// Surface roles.
	std::vector<ter_num_t> deep_water, shallow_water, river, shore, grass, forest, hills, mountains;
	// Town roles. `ground` is the open town floor (grass in BoE), `street` is the
	// paved road (walkway/road), `floor` is a building interior and `wall` a
	// building wall.
	std::vector<ter_num_t> ground, street, floor, wall;
	// Extra town decoration.
	std::vector<ter_num_t> tree, town_water;
	// Underground terrains: solid rock (walls) and cavern floor.
	std::vector<ter_num_t> rock, cavern;
	// Feature terrains.
	std::vector<ter_num_t> bridge;         // walkable river crossing
	std::vector<ter_num_t> poison;         // dangerous/swamp land
	std::vector<ter_num_t> cave_entrance;  // visible way down (and back up)
	std::vector<ter_num_t> town_marker;    // outdoor tile that opens a town
	std::vector<ter_num_t> sign;           // outdoor wooden sign/obelisk
	std::vector<ter_num_t> wall_sign;      // sign mounted on a building wall
};

/// Everything that makes a generated world belong to one game. The defaults are
/// BoE's; games/<id>/endless.xml can replace any of them. Role patterns are
/// case-insensitive substrings matched against the template scenario's terrain
/// names, so a curated profile does not depend on terrain ids (which are
/// per-scenario in BoE).
struct endless_rules {
	// Terrain bands, in [0, 1] elevation.
	double sea_level = 0.20;
	double shore_level = 0.25;
	double hill_level = 0.56;
	double mountain_level = 0.70;
	double forest_moisture = 0.72;
	// Noise shape. The base field is deliberately low-frequency: authored BoE
	// outdoor maps have mountain ranges and hill masses spanning most of a
	// sector, not 8-tile blobs.
	double scale = 64.0;
	double roughness = 0.30;
	int octaves = 3;
	int smoothing = 2;
	// Domain warping makes region boundaries wind instead of reading as blobs.
	double warp_scale = 48.0;
	double warp_amount = 16.0;
	// Trees are scattered on grass, not a separate biome.
	double tree_threshold = 0.72;
	double tree_scale = 8.0;
	// Target fractions of the surface. Calibrated to elevation quantiles once
	// per world so the proportions do not drift with the seed.
	double mountain_fraction = 0.29;
	double hill_fraction = 0.15;
	double water_fraction = 0.02;
	// Rivers: winding bands of a second noise field, only in the lowlands.
	bool rivers = true;
	double river_width = 0.006;
	double river_min_elevation = 0.20;
	double river_max_elevation = 0.55;
	int river_channels = 1;
	// Poison/swamp patches: low, very wet land.
	double poison_moisture = 0.78;
	double poison_chance = 0.25;
	// Towns.
	double town_chance = 0.18;
	unsigned town_size = 32;
	/// Tiles of outdoor-looking terrain around the town proper. The leave-town
	/// teleport fires when the party steps outside `in_town_rect`.
	unsigned town_margin = 4;
	unsigned town_block = 8;
	int building_min = 4;
	int building_max = 7;
	int npcs_min = 3;
	int npcs_max = 7;
	int town_shops = 3;
	int town_items_min = 1;
	int town_items_max = 3;
	// Features.
	bool underground = true;
	double stair_chance = 0.55;
	double secret_chance = 0.10;
	double vista_chance = 0.16;
	int wander_groups = 4;
	// Naming. Town names are "<prefix><suffix>", or a full name if the lists are
	// empty. Signs use the short name.
	std::vector<std::string> town_prefixes;
	std::vector<std::string> town_suffixes;
	std::vector<std::string> vista_texts;
	std::vector<std::string> secret_texts;
	std::vector<std::string> region_names;

	// Role patterns: name substrings (already lowercase) for palette inference.
	struct role_patterns {
		std::vector<std::string> grass, shore, forest, hills, mountains;
		std::vector<std::string> deep_water, shallow_water, river;
		std::vector<std::string> ground, street, floor, wall;
		std::vector<std::string> tree, town_water;
		std::vector<std::string> rock, cavern;
		std::vector<std::string> bridge, poison, cave_entrance, town_marker, sign, wall_sign;
	} match;

	// Explicit palette overrides (ids). Empty means "infer from the template".
	terrain_palette palette;
};

/// The rules in effect for the current game profile. Before a profile is chosen
/// this is BoE's built-in default.
const endless_rules& current_endless_rules();
/// The built-in rules (BoE's), before any profile file is applied.
const endless_rules& default_endless_rules();
void set_endless_rules(const endless_rules& rules);
/// Load a games/<id>/endless.xml. Returns false and fills `err` on failure.
bool load_endless_rules(const std::filesystem::path& path, endless_rules& out, std::string& err);

/// Endless has two outdoor layers: the surface and the caves below it. They are
/// generated from the same seed with different rules, so a dungeon lies "under"
/// the same coordinates as the surface.
enum class world_layer { SURFACE, UNDERGROUND };

struct world_params {
	std::uint64_t seed = 0;
	world_layer layer = world_layer::SURFACE;
	/// Size of one generated sector, in tiles.
	unsigned sector_size = AREA_MEDIUM;
	/// Size of a generated town, in tiles (a multiple of 8 works best).
	unsigned town_size = 32;
	/// Base feature size in tiles (larger = smoother, bigger continents).
	double scale = 64.0;
	/// How much fine detail is layered on top of the base feature.
	double roughness = 0.30;
	int octaves = 3;
	double warp_scale = 48.0, warp_amount = 16.0;
	double tree_threshold = 0.72, tree_scale = 8.0;
	/// Majority-filter passes after generation. BoE draws a trim wherever two
	/// ground types meet, so single-tile speckle looks like boxes everywhere;
	/// smoothing is what makes the world read as landmasses.
	int smoothing = 2;
	// Terrain bands and feature switches, copied from the rules.
	double sea_level = 0.20, shore_level = 0.25, hill_level = 0.56, mountain_level = 0.70;
	double forest_moisture = 0.72;
	bool rivers = true;
	double river_width = 0.006, river_min_elevation = 0.20, river_max_elevation = 0.55;
	int river_channels = 1;
	double poison_moisture = 0.78, poison_chance = 0.25;
	// Set by calibrate_bands() in generate_world; defaults are a fallback for
	// direct calls to generate_sector().
	double mountain_fraction = 0.29, hill_fraction = 0.15, water_fraction = 0.02;
	// Town shape and contents.
	double town_chance = 0.18;
	unsigned town_block = 8;
	unsigned town_margin = 4;
	int building_min = 4, building_max = 7;
	int npcs_min = 3, npcs_max = 7;
	int town_shops = 3;
	int town_items_min = 1, town_items_max = 3;
	// Features.
	double stair_chance = 0.55;
	double secret_chance = 0.10;
	double vista_chance = 0.16;
	int wander_groups = 4;
	/// Force this sector to be a town even if the roll says no (the start sector).
	bool force_town = false;
	/// Draw roads. Off for isolated terrain/trim tests.
	bool generate_roads = true;
	terrain_palette palette;
	/// The rules this world was built from, for naming and town style. Not owned.
	const endless_rules* rules = nullptr;
	/// The template scenario, used only to read terrain blocking properties.
	const cScenario* scenario = nullptr;
};

/// Elevation and moisture at a world tile, both in [0, 1]. Pure functions of the
/// parameters, so they can be sampled in any order.
double elevation(const world_params& params, int wx, int wy);
double moisture(const world_params& params, int wx, int wy);

/// The terrain the generator would place at a world tile.
ter_num_t tile_terrain(const world_params& params, int wx, int wy);

/// One sector in eight holds a town, decided from the seed alone. There are no
/// towns underground.
bool has_town(const world_params& params, location sector);

/// Whether a tile is solid rock / impassable cave wall (underground only).
bool is_rock(const world_params& params, int wx, int wy);

/// Whether a tile is a river tile on the surface.
bool is_river(const world_params& params, int wx, int wy);

/// Where in the sector the town entrance belongs: always a walkable land tile.
/// Returns (-1, -1) when the sector has no town.
location town_site(const world_params& params, location sector);

/// Does a road cross the edge between `sector` and its neighbour in direction
/// `dir`? Decided from the *pair* of sectors, so both sides always agree.
/// `dir` must be one of the four cardinal directions.
bool road_crossing(const world_params& params, location sector, int dir);

/// Fill `out` with the sector at `sector` (sector coordinates, not tiles).
/// Fills terrain and roads; leaves encounters, city entrances and specials for
/// the caller (they need scenario-wide data that generation should not invent).
void generate_sector(const world_params& params, cOutdoors& out, location sector);

/// Generate a town's map for `sector`. Returns the doorways of the buildings it
/// placed; the caller uses them for shops, signs and the starting room.
std::vector<location> generate_town(const world_params& params, cTown& town, location sector, location* start_inside = nullptr);

/// One shop's worth of stock, added to `scen.shops`; returns its index.
/// `stock` is a prefix of the scenario's item list to draw from.
int add_shop(cScenario& scen, const cScenario& items_from, int first_item, int count);

/// Put a town entrance at the sector's town site, so the generated town can be
/// entered from the outdoor map.
void add_town_entrance(const world_params& params, cOutdoors& out, location sector, int town_index);

/// Furnish a generated town: townsfolk drawn from the scenario's monsters, preset
/// items, a tavern, an exit back to the outdoor sector, and shops in its
/// buildings (which is why this needs a mutable scenario — the shops and their
/// trigger nodes are scenario data). Every choice is derived from the seed.
/// `start_inside` receives a floor tile suitable for the party's first room.
void furnish_town(const world_params& params, cTown& town, location sector,
	cScenario& scen, int out_sector_index, const std::vector<location>& doorways,
	location* start_inside = nullptr);

/// Description of a whole Endless world.
struct endless_world {
	std::uint64_t seed = 0;
	/// Sectors along each axis of the surface; the caves are a second block of
	/// the same outdoor grid, so the grid is (2 * extent) x extent.
	unsigned extent = 8;
	unsigned sector_size = AREA_MEDIUM;
	unsigned town_size = 32;
	location start_sector = {0, 0};
	/// Terrain to draw from. If empty, one is derived from the scenario.
	terrain_palette palette;
	/// Rules override. If unset, the current game profile's rules are used.
	std::optional<endless_rules> rules;
};

/// Sector coordinate of the caves under `surface_sector` (same place, second
/// block of the grid).
location underground_sector(const endless_world& world, location surface_sector);

/// Build the whole outdoor grid and its towns into `scen`: surface on the left
/// half, caves on the right half, with a town wherever the world has one, roads
/// between them, signs naming them, staircases joining the two layers, and
/// secrets/vistas/encounters scattered through both.
void generate_world(const endless_world& world, cScenario& scen);

/// Regenerate the scenario's world if it describes one. Called after a scenario
/// is loaded, before any save data is applied over it.
void apply_endless(cScenario& scen);

/// A world requested on the command line (`--endless`). `load_scenario()` applies
/// it to whatever scenario it loads, and clears it, so `--endless` can run on top
/// of a template scenario.
struct world_request {
	bool active = false;
	endless_world world;
	/// Scenario to use as the template for terrain, items and monsters.
	std::string template_scen;
};
void request_world(const world_request& request);
const world_request& pending_world();
/// If a request is pending, make `scen` describe that world. Returns true if it did.
bool apply_pending_request(cScenario& scen);

/// Convenience: build a palette from a loaded scenario's terrain, choosing the
/// first terrain matching each role by its properties.
terrain_palette palette_from_scenario(const cScenario& scen);
terrain_palette palette_from_scenario(const cScenario& scen, const endless_rules& rules);

} // namespace endless

#endif
