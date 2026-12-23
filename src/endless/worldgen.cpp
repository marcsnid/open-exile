//
//  worldgen.cpp
//  BoE
//

#include "endless/worldgen.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

#include "gamedef/ruleset.hpp"
#include "scenario/scenario.hpp"
#include "scenario/shop.hpp"
#include "scenario/terrain.hpp"
#include "scenario/town.hpp"
#include "tools/xml.hpp"

extern xml::Document xmlDocFromStream(std::istream& stream, std::string name);

namespace endless {
namespace {

/// splitmix64: a small, fast, well-mixed hash. Deterministic across platforms.
std::uint64_t mix(std::uint64_t x) {
	x += 0x9e3779b97f4a7c15ull;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
	return x ^ (x >> 31);
}

double unit_hash(std::uint64_t h) {
	return double(h >> 11) / double(1ull << 53);
}

double lattice(std::uint64_t seed, int x, int y, int channel) {
	std::uint64_t h = seed;
	h = mix(h ^ (std::uint64_t(channel) << 56));
	h = mix(h ^ (std::uint64_t(std::uint32_t(x)) << 20));
	h = mix(h ^ std::uint64_t(std::uint32_t(y)));
	return unit_hash(h);
}

double smooth(double t) {
	// Smoothstep, so interpolated values have no visible lattice edges.
	return t * t * (3.0 - 2.0 * t);
}

double value_noise(std::uint64_t seed, double x, double y, int channel) {
	int x0 = int(std::floor(x)), y0 = int(std::floor(y));
	double fx = smooth(x - x0), fy = smooth(y - y0);
	double a = lattice(seed, x0, y0, channel), b = lattice(seed, x0 + 1, y0, channel);
	double c = lattice(seed, x0, y0 + 1, channel), d = lattice(seed, x0 + 1, y0 + 1, channel);
	double top = a + (b - a) * fx;
	double bottom = c + (d - c) * fx;
	return top + (bottom - top) * fy;
}

/// Fractal sum of value noise at an explicit scale, normalised to [0, 1).
double fractal_scaled(const world_params& params, double x, double y, int channel,
		double scale, int octaves, double roughness) {
	double total = 0, amplitude = 1, norm = 0;
	int oct = octaves < 1 ? 1 : octaves;
	for(int i = 0; i < oct; i++) {
		total += value_noise(params.seed, x / scale, y / scale, channel + i) * amplitude;
		norm += amplitude;
		amplitude *= roughness;
		scale *= 0.5;
	}
	return norm > 0 ? total / norm : 0;
}

double fractal(const world_params& params, double x, double y, int channel) {
	return fractal_scaled(params, x, y, channel, params.scale, params.octaves, params.roughness);
}

/// A world-level decision keyed by a sector: same seed and sector, same answer.
double sector_roll(const world_params& params, location sector, int channel) {
	std::uint64_t h = mix(params.seed ^ (std::uint64_t(channel) * 0x2545f4914f6cdd1dull));
	h = mix(h ^ (std::uint64_t(std::uint32_t(sector.x)) << 32));
	h = mix(h ^ std::uint64_t(std::uint32_t(sector.y)));
	return unit_hash(h);
}

/// A world-level decision keyed by an arbitrary pair of integers.
double point_roll(const world_params& params, int x, int y, int channel) {
	std::uint64_t h = mix(params.seed ^ (std::uint64_t(channel) * 0x2545f4914f6cdd1dull));
	h = mix(h ^ (std::uint64_t(std::uint32_t(x)) << 20));
	h = mix(h ^ std::uint64_t(std::uint32_t(y)));
	return unit_hash(h);
}

/// True when a road crosses from `a` to its neighbour in `dir`. The pair is
/// canonicalised (so the same decision is reached from either side) and sorted so
/// that a link is directional-independent.
bool edge_link(const world_params& params, location a, location b) {
	if(b.x < a.x || (b.x == a.x && b.y < a.y)) std::swap(a, b);
	std::uint64_t h = mix(params.seed ^ 0x5bf03635ull);
	h = mix(h ^ (std::uint64_t(std::uint32_t(a.x)) << 40) ^ std::uint64_t(std::uint32_t(a.y)));
	h = mix(h ^ (std::uint64_t(std::uint32_t(b.x)) << 20) ^ std::uint64_t(std::uint32_t(b.y)));
	// About two edges in three carry a road.
	return unit_hash(h) < 0.66;
}

/// The terrain roles the generator thinks in. Keeping roles separate from ids is
/// what lets a game profile decide which art plays each role.
enum class role {
	DEEP_WATER, SHALLOW_WATER, RIVER, SHORE, GRASS, FOREST, HILLS, MOUNTAINS, POISON,
	ROCK, CAVERN,
};

ter_num_t pick(const std::vector<ter_num_t>& preferred, ter_num_t fallback) {
	return preferred.empty() ? fallback : preferred.front();
}

/// Choose one of the role's terrains, in 3x3 patches. BoE art has dozens of
/// decorative variants per family; using them makes the world read as an authored
/// map instead of one repeated tile.
ter_num_t variant_pick(std::uint64_t seed, const std::vector<ter_num_t>& list, ter_num_t fallback,
		int wx, int wy, int channel, double primary_weight = 0.92) {
	if(list.empty()) return fallback;
	if(list.size() == 1) return list.front();
	std::uint64_t h = mix(seed ^ (std::uint64_t(channel) * 0x9e3779b9ull));
	h = mix(h ^ (std::uint64_t(std::uint32_t(wx / 3)) << 20));
	h = mix(h ^ std::uint64_t(std::uint32_t(wy / 3)));
	if(unit_hash(h) < primary_weight) return list.front();
	std::uint64_t h2 = mix(h ^ 0x9e3779b9ull);
	return list[1 + size_t(unit_hash(h2) * double(list.size() - 1)) % (list.size() - 1)];
}

bool role_is_passable(role r) {
	switch(r) {
		case role::DEEP_WATER: case role::SHALLOW_WATER: case role::RIVER:
		case role::MOUNTAINS: case role::ROCK:
			return false;
		default:
			return true;
	}
}

/// A river is a band around a contour of a second noise field, only in the
/// lowlands. Two channels give two independent networks; the band narrows as the
/// land rises, so rivers look like they flow downhill.
bool river_at(const world_params& params, int wx, int wy, double height) {
	if(!params.rivers) return false;
	if(height < params.sea_level || height >= params.river_max_elevation) return false;
	double t = (height - params.river_min_elevation) /
		std::max(0.001, params.river_max_elevation - params.river_min_elevation);
	t = std::clamp(t, 0.0, 1.0);
	double width = params.river_width * (1.0 - 0.55 * t);
	int channels = std::max(1, params.river_channels);
	for(int c = 0; c < channels; c++) {
		double n = fractal(params, wx * 0.8, wy * 0.8, 2100 + c * 11);
		if(std::abs(n - 0.5) < width) return true;
	}
	return false;
}

/// Poison/swamp patches on low, very wet land.
bool poison_at(const world_params& params, int wx, int wy, double height, double wet) {
	if(params.palette.poison.empty()) return false;
	if(height >= params.shore_level + 0.10) return false;
	if(wet <= params.poison_moisture) return false;
	return point_roll(params, wx, wy, 3000) < params.poison_chance;
}


/// Trees are a sparse overlay on grass, not a biome. The authored maps have
/// 1–6 tile clumps of trees scattered through open ground.
bool tree_at(const world_params& params, int wx, int wy) {
	double n = fractal_scaled(params, wx, wy, 400, params.tree_scale, 2, 0.5);
	return n > params.tree_threshold;
}

role role_at(const world_params& params, int wx, int wy) {
	if(params.layer == world_layer::UNDERGROUND) {
		// A second, coarser noise field decides where the rock is; the rest is
		// open cavern floor.
		double cavern = fractal(params, wx, wy, 5000);
		return cavern > 0.56 ? role::ROCK : role::CAVERN;
	}
	double height = elevation(params, wx, wy);
	double wet = moisture(params, wx, wy);
	if(height < params.sea_level) return role::DEEP_WATER;
	if(height < params.shore_level) return role::SHALLOW_WATER;
	if(river_at(params, wx, wy, height)) return role::RIVER;
	if(height > params.mountain_level) return role::MOUNTAINS;
	if(height > params.hill_level) return role::HILLS;
	if(poison_at(params, wx, wy, height, wet)) return role::POISON;
	if(tree_at(params, wx, wy)) return role::FOREST;
	return role::GRASS;
}

/// Deep, shallow and river water are one family for trim purposes. Without
/// this, every deep/shallow boundary draws a coastline inside the lake.
bool role_same_family(role a, role b) {
	auto is_water = [](role r) {
		return r == role::DEEP_WATER || r == role::SHALLOW_WATER || r == role::RIVER;
	};
	if(is_water(a) && is_water(b)) return true;
	return a == b;
}

/// Which directional edge variant a tile needs. BoE stores the trim on the
/// terrain tile (Mountains s/n/e/w, Water s/n/e/w, Cave Wall s/n/e/w, ...), so
/// choosing the right variant is what makes an edge meet its neighbour instead
/// of showing the wrong side.
eTrimType edge_trim_type(bool n, bool s, bool e, bool w, bool ne, bool se, bool sw, bool nw) {
	bool nf = !n, sf = !s, ef = !e, wf = !w;
	if(sf && ef) return eTrimType::SE;
	if(sf && wf) return eTrimType::SW;
	if(nf && ef) return eTrimType::NE;
	if(nf && wf) return eTrimType::NW;
	if(sf) return eTrimType::S;
	if(nf) return eTrimType::N;
	if(ef) return eTrimType::E;
	if(wf) return eTrimType::W;
	// Concave (inner) corners. The authored maps name the inner variant by the
	// corner *opposite* the land/other tile: a water tile with land at its SW
	// diagonal uses `ne-inner`, land at NW uses `se-inner`, land at NE uses
	// `sw-inner`, and land at SE uses `nw-inner`. Getting this backwards puts an
	// extra row of edge art outside the main coastline.
	if(!sw) return eTrimType::NE_INNER;
	if(!nw) return eTrimType::SE_INNER;
	if(!ne) return eTrimType::SW_INNER;
	if(!se) return eTrimType::NW_INNER;
	return eTrimType::NONE;
}

eTrimType edge_trim_at(const world_params& params, int wx, int wy, role self) {
	auto same = [&](int nx, int ny) { return role_same_family(role_at(params, nx, ny), self); };
	return edge_trim_type(same(wx, wy - 1), same(wx, wy + 1), same(wx + 1, wy), same(wx - 1, wy),
		same(wx + 1, wy - 1), same(wx + 1, wy + 1), same(wx - 1, wy + 1), same(wx - 1, wy - 1));
}

eTrimType edge_trim_grid(const world_params& params, const std::vector<std::vector<role>>& roles,
		int x, int y, int wx, int wy, role self) {
	int dim = int(roles.size());
	auto same = [&](int nx, int ny, int dx, int dy) {
		if(nx >= 0 && ny >= 0 && nx < dim && ny < dim) return role_same_family(roles[nx][ny], self);
		// At a sector boundary the neighbouring sector has the same world roles;
		// sample it so the edge matches across the seam.
		return role_same_family(role_at(params, wx + dx, wy + dy), self);
	};
	return edge_trim_type(same(x, y - 1, 0, -1), same(x, y + 1, 0, 1),
		same(x + 1, y, 1, 0), same(x - 1, y, -1, 0),
		same(x + 1, y - 1, 1, -1), same(x + 1, y + 1, 1, 1),
		same(x - 1, y + 1, -1, 1), same(x - 1, y - 1, -1, -1));
}

/// Pick the terrain in `list` whose trim_type is `trim`. The list contains all
/// variants of one ground family, so the first match is the right art.
ter_num_t trim_terrain(const world_params& params, const std::vector<ter_num_t>& list,
		eTrimType trim, ter_num_t fallback) {
	if(params.scenario && trim != eTrimType::NONE) {
		for(ter_num_t ter : list) {
			if(size_t(ter) >= params.scenario->ter_types.size()) continue;
			if(params.scenario->ter_types[ter].trim_type == trim) return ter;
		}
	}
	return pick(list, fallback);
}

ter_num_t role_terrain_trim(const world_params& params, role r, int wx, int wy,
		const std::vector<std::vector<role>>* roles = nullptr, int lx = 0, int ly = 0) {
	const terrain_palette& pal = params.palette;
	ter_num_t basic = pick(pal.grass, pick(pal.shore, 0));
	auto trim_of = [&](role self) {
		return roles ? edge_trim_grid(params, *roles, lx, ly, wx, wy, self)
			: edge_trim_at(params, wx, wy, self);
	};
	switch(r) {
		case role::DEEP_WATER:
			return trim_terrain(params, pal.deep_water, trim_of(r),
				variant_pick(params.seed, pal.deep_water, pick(pal.shallow_water, basic), wx, wy, 1, 1.0));
		case role::SHALLOW_WATER:
			return trim_terrain(params, pal.shallow_water, trim_of(r),
				variant_pick(params.seed, pal.shallow_water, pick(pal.deep_water, basic), wx, wy, 2, 1.0));
		case role::RIVER:
			return trim_terrain(params, pal.river, trim_of(r),
				variant_pick(params.seed, pal.river, pick(pal.shallow_water, basic), wx, wy, 3, 1.0));
		case role::HILLS:
			return trim_terrain(params, pal.hills, trim_of(r),
				variant_pick(params.seed, pal.hills, pick(pal.grass, basic), wx, wy, 6, 1.0));
		case role::MOUNTAINS:
			return trim_terrain(params, pal.mountains, trim_of(r),
				variant_pick(params.seed, pal.mountains, pick(pal.hills, basic), wx, wy, 7, 1.0));
		case role::ROCK:
			return trim_terrain(params, pal.rock, trim_of(r),
				variant_pick(params.seed, pal.rock, pick(pal.cavern, basic), wx, wy, 9, 1.0));
		case role::SHORE:
			return variant_pick(params.seed, pal.shore, basic, wx, wy, 4, 0.92);
		case role::FOREST:
			return variant_pick(params.seed, pal.forest, basic, wx, wy, 5, 0.55);
		case role::POISON:
			return variant_pick(params.seed, pal.poison, pick(pal.forest, basic), wx, wy, 8, 0.92);
		case role::CAVERN:
			return variant_pick(params.seed, pal.cavern, pick(pal.rock, basic), wx, wy, 10, 0.92);
		case role::GRASS:
		default:
			return variant_pick(params.seed, pal.grass, basic, wx, wy, 0, 0.92);
	}
}

/// The base (non-trim) terrain for a role. Passability only needs a
/// representative terrain, and this avoids the eight neighbour lookups that
/// trim selection does.
ter_num_t role_primary(const world_params& params, role r) {
	const terrain_palette& pal = params.palette;
	ter_num_t basic = pick(pal.grass, pick(pal.shore, 0));
	switch(r) {
		case role::DEEP_WATER: return pick(pal.deep_water, pick(pal.shallow_water, basic));
		case role::SHALLOW_WATER: return pick(pal.shallow_water, pick(pal.deep_water, basic));
		case role::RIVER: return pick(pal.river, pick(pal.shallow_water, basic));
		case role::SHORE: return pick(pal.shore, basic);
		case role::FOREST: return pick(pal.forest, basic);
		case role::HILLS: return pick(pal.hills, pick(pal.grass, basic));
		case role::MOUNTAINS: return pick(pal.mountains, pick(pal.hills, basic));
		case role::POISON: return pick(pal.poison, pick(pal.forest, basic));
		case role::ROCK: return pick(pal.rock, pick(pal.cavern, basic));
		case role::CAVERN: return pick(pal.cavern, pick(pal.rock, basic));
		case role::GRASS:
		default: return pick(pal.grass, basic);
	}
}

/// Whether the actual terrain at a world tile can be walked on. Uses the
/// scenario's terrain properties when available, because "forest" art in BoE is
/// sometimes a blocking tree and sometimes a walkable shrub.
bool tile_passable(const world_params& params, int wx, int wy) {
	ter_num_t ter = role_primary(params, role_at(params, wx, wy));
	if(params.scenario && size_t(ter) < params.scenario->ter_types.size()) {
		const cTerrain& t = params.scenario->ter_types[ter];
		if(t.special == eTerSpec::BRIDGE) return true;
		switch(t.blockage) {
			case eTerObstruct::CLEAR:
			case eTerObstruct::BLOCK_SIGHT:
			case eTerObstruct::BLOCK_MONSTERS:
				return true;
			default:
				return false;
		}
	}
	return role_is_passable(role_at(params, wx, wy));
}

/// Paths may cross rivers (the road becomes a bridge); everything else follows
/// walkability.
bool path_passable(const world_params& params, int wx, int wy) {
	if(params.layer == world_layer::SURFACE && river_at(params, wx, wy, elevation(params, wx, wy)))
		return true;
	// A road may carve a pass through a mountain range; `lay_road` turns those
	// tiles into ground. Without this the large authored-style ranges would
	// disconnect whole sectors.
	role r = role_at(params, wx, wy);
	if(r == role::MOUNTAINS || r == role::ROCK) return true;
	return tile_passable(params, wx, wy);
}

} // namespace

// ---------------------------------------------------------------------------
// Rules: the built-in BoE defaults and games/<id>/endless.xml
// ---------------------------------------------------------------------------

namespace {
std::string lower(std::string s) {
	for(char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::vector<std::string> split_list(const std::string& text) {
	std::vector<std::string> out;
	std::string part;
	std::istringstream in(text);
	while(std::getline(in, part, ',')) {
		part = lower(part);
		size_t a = part.find_first_not_of(" \t");
		size_t b = part.find_last_not_of(" \t");
		if(a == std::string::npos) continue;
		out.push_back(part.substr(a, b - a + 1));
	}
	return out;
}

endless_rules make_default_rules() {
	endless_rules r;
	// Terrain names are matched case-insensitively against the template's own
	// terrain list. These are the families BoE scenarios share; ids differ from
	// scenario to scenario, names do not.
	r.match.grass = {"grass", "crops"};
	r.match.shore = {"small island", "beach", "sand", "shore"};
	r.match.forest = {"tree", "shrubbery", "mushrooms"};
	r.match.hills = {"hills"};
	r.match.mountains = {"mountain", "boulder", "fortress", "glowing wall"};
	r.match.deep_water = {"water"};
	r.match.shallow_water = {"water"};
	r.match.river = {"water"};
	r.match.ground = {"grass", "crops"};
	r.match.street = {"walkway", "road", "city", "town"};
	r.match.floor = {"floor", "marble floor"};
	r.match.wall = {"wall", "basalt", "adobe", "fortress"};
	r.match.tree = {"tree", "shrubbery", "mushrooms"};
	r.match.town_water = {"water", "small pool"};
	r.match.rock = {"cave wall", "huge wall", "glowing wall", "wall of refuse"};
	r.match.cavern = {"cave floor", "cavern"};
	r.match.bridge = {"bridge"};
	r.match.poison = {"swamp", "filth"};
	r.match.cave_entrance = {"cave entrance", "hole in ground", "pit"};
	r.match.town_marker = {"town", "hut", "tower", "hidden town", "city", "cave entrance", "cave", "pit", "fortress"};
	r.match.sign = {"sign"};
	r.match.wall_sign = {"sign", "rune"};

	r.town_prefixes = {"Ash", "Black", "Briar", "Cold", "Dun", "East", "Fair", "Grey",
		"High", "Iron", "Kings", "Lake", "Low", "Mill", "Moss", "North", "Old", "Pine",
		"Red", "Rook", "Salt", "Silver", "South", "Stone", "Thorn", "West", "White", "Wolf"};
	r.town_suffixes = {"ford", "haven", "hold", "keep", "mere", "moor", "rest", "run",
		"shire", "stead", "ton", "vale", "watch", "wick", "wood", "bridge", "gate", "fall"};
	r.vista_texts = {
		"You climb to a high place. The land falls away beneath you in folds of green and grey, and for a moment the whole world seems very small and very old.",
		"From this ridge you can see for miles. A river glints below, and far off a thin thread of smoke marks a town you have not visited yet.",
		"The wind is cold up here. Below, the country is spread out like a map, and you cannot help wondering what lies beyond the next line of hills.",
		"A weathered stone stands at the summit, worn smooth by centuries of rain. Someone has scratched a few words into it, but they are long past reading.",
	};
	r.secret_texts = {
		"You find a narrow crack in the rock, just wide enough to squeeze through. Inside, the air is cold and smells of old earth. There is nothing here now, but someone once lived here.",
		"Behind a curtain of roots you find a small hollow. A few bones, a rusted knife, and a child's wooden horse are arranged with care, as if someone meant to come back.",
		"The ground gives way under your foot and you stumble into a shallow pit. At the bottom, half buried, is a stone with a spiral carved into it. It is warm to the touch.",
		"A ring of standing stones stands in a clearing that should not be here. The birds are silent. In the centre, the grass is pressed flat in a circle, as though something danced there.",
		"You discover a cave mouth that is not on any map. Strange pale moss grows inside, and the walls are covered with handprints in red ochre. You do not stay long.",
	};
	r.region_names = {"The Broken Coast", "The Green Marches", "The Grey Downs", "The Old Kingdom",
		"The Salt Flats", "The Thornwood", "The Iron Hills", "The Long Vale"};
	return r;
}

endless_rules& mutable_rules() {
	static endless_rules rules = make_default_rules();
	return rules;
}

const endless_rules& default_rules() {
	static const endless_rules rules = make_default_rules();
	return rules;
}
} // namespace

const endless_rules& default_endless_rules() {
	return default_rules();
}

const endless_rules& current_endless_rules() {
	return mutable_rules();
}

void set_endless_rules(const endless_rules& rules) {
	mutable_rules() = rules;
}

namespace {
void read_role(xml::Element& elem, endless_rules& out) {
	std::string name;
	if(!elem.HasAttribute("name")) return;
	name = lower(elem.GetAttribute("name"));
	std::vector<std::string>* matches = nullptr;
	std::vector<ter_num_t>* ids = nullptr;
	auto bind = [&](const char* key, std::vector<std::string>& m, std::vector<ter_num_t>& p) {
		if(name != key) return false;
		matches = &m;
		ids = &p;
		return true;
	};
	if(bind("grass", out.match.grass, out.palette.grass)) {}
	else if(bind("shore", out.match.shore, out.palette.shore)) {}
	else if(bind("forest", out.match.forest, out.palette.forest)) {}
	else if(bind("hills", out.match.hills, out.palette.hills)) {}
	else if(bind("mountains", out.match.mountains, out.palette.mountains)) {}
	else if(bind("deep-water", out.match.deep_water, out.palette.deep_water)) {}
	else if(bind("shallow-water", out.match.shallow_water, out.palette.shallow_water)) {}
	else if(bind("river", out.match.river, out.palette.river)) {}
	else if(bind("ground", out.match.ground, out.palette.ground)) {}
	else if(bind("street", out.match.street, out.palette.street)) {}
	else if(bind("floor", out.match.floor, out.palette.floor)) {}
	else if(bind("wall", out.match.wall, out.palette.wall)) {}
	else if(bind("tree", out.match.tree, out.palette.tree)) {}
	else if(bind("town-water", out.match.town_water, out.palette.town_water)) {}
	else if(bind("rock", out.match.rock, out.palette.rock)) {}
	else if(bind("cavern", out.match.cavern, out.palette.cavern)) {}
	else if(bind("bridge", out.match.bridge, out.palette.bridge)) {}
	else if(bind("poison", out.match.poison, out.palette.poison)) {}
	else if(bind("cave-entrance", out.match.cave_entrance, out.palette.cave_entrance)) {}
	else if(bind("town-marker", out.match.town_marker, out.palette.town_marker)) {}
	else if(bind("sign", out.match.sign, out.palette.sign)) {}
	else if(bind("wall-sign", out.match.wall_sign, out.palette.wall_sign)) {}
	else return;
	if(elem.HasAttribute("match")) {
		matches->clear();
		*matches = split_list(elem.GetAttribute("match"));
	}
	if(elem.HasAttribute("id")) {
		ids->clear();
		ids->push_back(static_cast<ter_num_t>(util::lexical_cast<int>(elem.GetAttribute("id"))));
	}
}

template<typename T>
void attr(const xml::Element& elem, const char* name, T& out) {
	if(elem.HasAttribute(name)) elem.GetAttribute(name, &out);
}

void attr_bool(const xml::Element& elem, const char* name, bool& out) {
	if(!elem.HasAttribute(name)) return;
	std::string value = lower(elem.GetAttribute(name));
	out = (value == "true" || value == "1" || value == "yes" || value == "on");
}
} // namespace

bool load_endless_rules(const std::filesystem::path& path, endless_rules& out, std::string& err) {
	try {
		std::ifstream fin;
		fin.exceptions(std::ios::badbit);
		fin.open(path);
		if(!fin.is_open()) {
			err = "Could not open endless rules file: " + path.string();
			return false;
		}
		xml::Document doc = xmlDocFromStream(fin, path.filename().string());
		xml::Element* root = doc.FirstChildElement();
		std::string tag;
		root->GetValue(&tag);
		if(tag != "endless") {
			err = path.filename().string() + ": expected an <endless> element";
			return false;
		}
		for(xml::Element* elem : root->child_elements()) {
			std::string type;
			elem->GetValue(&type);
			if(type == "world") {
				attr(*elem, "scale", out.scale);
				attr(*elem, "roughness", out.roughness);
				attr(*elem, "octaves", out.octaves);
				attr(*elem, "smoothing", out.smoothing);
				attr(*elem, "sea", out.sea_level);
				attr(*elem, "shore", out.shore_level);
				attr(*elem, "hills", out.hill_level);
				attr(*elem, "mountains", out.mountain_level);
				attr(*elem, "forest-moisture", out.forest_moisture);
				attr(*elem, "warp-scale", out.warp_scale);
				attr(*elem, "warp-amount", out.warp_amount);
				attr(*elem, "tree-threshold", out.tree_threshold);
				attr(*elem, "tree-scale", out.tree_scale);
				attr(*elem, "mountain-fraction", out.mountain_fraction);
				attr(*elem, "hill-fraction", out.hill_fraction);
				attr(*elem, "water-fraction", out.water_fraction);
			} else if(type == "rivers") {
				attr_bool(*elem, "enabled", out.rivers);
				attr(*elem, "width", out.river_width);
				attr(*elem, "min-elevation", out.river_min_elevation);
				attr(*elem, "max-elevation", out.river_max_elevation);
				attr(*elem, "channels", out.river_channels);
			} else if(type == "poison") {
				attr(*elem, "moisture", out.poison_moisture);
				attr(*elem, "chance", out.poison_chance);
			} else if(type == "towns") {
				attr(*elem, "chance", out.town_chance);
				attr(*elem, "size", out.town_size);
				attr(*elem, "margin", out.town_margin);
				attr(*elem, "block", out.town_block);
				attr(*elem, "building-min", out.building_min);
				attr(*elem, "building-max", out.building_max);
				attr(*elem, "npcs-min", out.npcs_min);
				attr(*elem, "npcs-max", out.npcs_max);
				attr(*elem, "shops", out.town_shops);
				attr(*elem, "items-min", out.town_items_min);
				attr(*elem, "items-max", out.town_items_max);
			} else if(type == "features") {
				attr_bool(*elem, "underground", out.underground);
				attr(*elem, "stairs", out.stair_chance);
				attr(*elem, "secrets", out.secret_chance);
				attr(*elem, "vistas", out.vista_chance);
				attr(*elem, "wander-groups", out.wander_groups);
			} else if(type == "names") {
				for(xml::Element* item : elem->child_elements()) {
					std::string kind;
					item->GetValue(&kind);
					std::string text = item->GetText();
					if(text.empty()) continue;
					if(kind == "town-prefix") out.town_prefixes.push_back(text);
					else if(kind == "town-suffix") out.town_suffixes.push_back(text);
					else if(kind == "vista") out.vista_texts.push_back(text);
					else if(kind == "secret") out.secret_texts.push_back(text);
					else if(kind == "region") out.region_names.push_back(text);
				}
			} else if(type == "palette") {
				for(xml::Element* item : elem->child_elements())
					read_role(*item, out);
			}
		}
		return true;
	} catch(const std::exception& e) {
		err = path.filename().string() + ": " + e.what();
		return false;
	}
}

// ---------------------------------------------------------------------------
// Elevation / terrain
// ---------------------------------------------------------------------------

double elevation(const world_params& params, int wx, int wy) {
	double x = wx, y = wy;
	if(params.warp_amount > 0) {
		double dx = fractal_scaled(params, wx, wy, 200, params.warp_scale, 2, 0.5) - 0.5;
		double dy = fractal_scaled(params, wx, wy, 300, params.warp_scale, 2, 0.5) - 0.5;
		x += dx * params.warp_amount;
		y += dy * params.warp_amount;
	}
	return fractal_scaled(params, x, y, 0, params.scale, params.octaves, params.roughness);
}

double moisture(const world_params& params, int wx, int wy) {
	return fractal(params, wx, wy, 1000);
}


bool is_river(const world_params& params, int wx, int wy) {
	if(params.layer == world_layer::UNDERGROUND) return false;
	return river_at(params, wx, wy, elevation(params, wx, wy));
}

ter_num_t tile_terrain(const world_params& params, int wx, int wy) {
	return role_terrain_trim(params, role_at(params, wx, wy), wx, wy);
}

bool is_rock(const world_params& params, int wx, int wy) {
	return role_at(params, wx, wy) == role::ROCK;
}

namespace {
/// Seeded candidate town position: a seeded spot nudged to the nearest buildable
/// land tile.
location candidate_site(const world_params& params, location sector) {
	unsigned size = params.sector_size ? params.sector_size : 48;
	int base_x = sector.x * int(size), base_y = sector.y * int(size);
	int start_x = int(sector_roll(params, sector, 2) * (size - 8)) + 4;
	int start_y = int(sector_roll(params, sector, 3) * (size - 8)) + 4;
	int limit = int(size) / 2 - 2;
	for(int radius = 0; radius < limit; radius++) {
		for(int dy = -radius; dy <= radius; dy++) {
			for(int dx = -radius; dx <= radius; dx++) {
				if(std::max(std::abs(dx), std::abs(dy)) != radius) continue;
				int x = start_x + dx, y = start_y + dy;
				if(x < 2 || y < 2 || x >= int(size) - 2 || y >= int(size) - 2) continue;
				if(tile_passable(params, base_x + x, base_y + y)) return {x, y};
			}
		}
	}
	return {-1, -1};
}

/// Can the site be walked to from some sector edge? If not, a town there could
/// never be reached: roads are only drawn over passable land.
bool site_reaches_edge(const world_params& params, location sector, location site) {
	unsigned size = params.sector_size ? params.sector_size : 48;
	int base_x = sector.x * int(size), base_y = sector.y * int(size);
	std::vector<std::vector<bool>> seen(size, std::vector<bool>(size, false));
	std::vector<location> queue = {site};
	seen[site.x][site.y] = true;
	while(!queue.empty()) {
		location here = queue.back();
		queue.pop_back();
		if(here.x == 0 || here.y == 0 || here.x == int(size) - 1 || here.y == int(size) - 1)
			return true;
		for(location step : {location{-1, 0}, location{1, 0}, location{0, -1}, location{0, 1}}) {
			int nx = here.x + step.x, ny = here.y + step.y;
			if(nx < 0 || ny < 0 || nx >= int(size) || ny >= int(size)) continue;
			if(seen[nx][ny] || !path_passable(params, base_x + nx, base_y + ny)) continue;
			seen[nx][ny] = true;
			queue.push_back({nx, ny});
		}
	}
	return false;
}
} // namespace

namespace {
// Declared before use; defined below with the rest of the pathfinding.
std::vector<location> land_path(const world_params& params, location sector, location from, location to);

location hub_of(const world_params& params, location sector) {
	location site = candidate_site(params, sector);
	if(site.x >= 0) return site;
	unsigned size = params.sector_size ? params.sector_size : 48;
	return {int(size) / 2, int(size) / 2};
}

location edge_midpoint(const world_params& params, int dir) {
	unsigned size = params.sector_size ? params.sector_size : 48;
	int mid = int(size) / 2;
	switch(dir) {
		case DIR_N: return {mid, 0};
		case DIR_E: return {int(size) - 1, mid};
		case DIR_S: return {mid, int(size) - 1};
		case DIR_W: return {0, mid};
	}
	return {mid, mid};
}

int opposite_direction(int dir) {
	switch(dir) {
		case DIR_N: return DIR_S;
		case DIR_E: return DIR_W;
		case DIR_S: return DIR_N;
		case DIR_W: return DIR_E;
	}
	return dir;
}

bool edge_is_land(const world_params& params, location sector, int dir) {
	location edge = edge_midpoint(params, dir);
	unsigned size = params.sector_size ? params.sector_size : 48;
	return path_passable(params, sector.x * int(size) + edge.x, sector.y * int(size) + edge.y);
}

/// Both sides of a crossing have to be able to reach it from their own hub,
/// otherwise one side would draw a road the other cannot join.
bool hub_reaches_edge(const world_params& params, location sector, int dir) {
	if(!edge_is_land(params, sector, dir)) return false;
	return !land_path(params, sector, hub_of(params, sector), edge_midpoint(params, dir)).empty();
}

/// Shortest walkable path between two tiles of a sector, or empty if there is
/// none. BFS with parent pointers, so it is deterministic and always finds the
/// shortest route through the terrain the map actually has.
std::vector<location> land_path(const world_params& params, location sector, location from, location to) {
	unsigned size = params.sector_size ? params.sector_size : 48;
	int base_x = sector.x * int(size), base_y = sector.y * int(size);
	if(from.x < 0 || from.y < 0 || to.x < 0 || to.y < 0) return {};
	std::vector<std::vector<location>> parent(size, std::vector<location>(size, {-1, -1}));
	std::vector<std::vector<bool>> seen(size, std::vector<bool>(size, false));
	std::vector<location> queue = {from};
	seen[from.x][from.y] = true;
	bool found = false;
	for(size_t head = 0; head < queue.size() && !found; head++) {
		location here = queue[head];
		for(location step : {location{-1, 0}, location{1, 0}, location{0, -1}, location{0, 1}}) {
			int nx = here.x + step.x, ny = here.y + step.y;
			if(nx < 0 || ny < 0 || nx >= int(size) || ny >= int(size)) continue;
			if(seen[nx][ny] || !path_passable(params, base_x + nx, base_y + ny)) continue;
			seen[nx][ny] = true;
			parent[nx][ny] = here;
			queue.push_back({nx, ny});
			if(nx == to.x && ny == to.y) {
				found = true;
				break;
			}
		}
	}
	if(!found) return {};
	std::vector<location> path;
	for(location at = to; at.x >= 0; at = parent[at.x][at.y]) {
		path.push_back(at);
		if(at.x == from.x && at.y == from.y) break;
	}
	std::reverse(path.begin(), path.end());
	return path;
}
} // namespace

bool has_town(const world_params& params, location sector) {
	if(params.layer == world_layer::UNDERGROUND) return false;
	if(sector_roll(params, sector, 1) >= params.town_chance) return false;
	// Only where the town can actually be walked to from the sector edge.
	location site = candidate_site(params, sector);
	if(site.x < 0) return false;
	return site_reaches_edge(params, sector, site);
}

location town_site(const world_params& params, location sector) {
	if(!has_town(params, sector)) return {-1, -1};
	return candidate_site(params, sector);
}

bool road_crossing(const world_params& params, location sector, int dir) {
	if(params.layer == world_layer::UNDERGROUND) return false;
	location neighbour = sector;
	switch(dir) {
		case DIR_N: neighbour.y--; break;
		case DIR_E: neighbour.x++; break;
		case DIR_S: neighbour.y++; break;
		case DIR_W: neighbour.x--; break;
		default: return false;
	}
	if(!edge_link(params, sector, neighbour)) return false;
	// The decision must be identical from either side, so both are consulted.
	return hub_reaches_edge(params, sector, dir) && hub_reaches_edge(params, neighbour, opposite_direction(dir));
}

/// Draw a road tile, keeping it on land: a road that runs into water stops.
static void lay_road(const world_params& params, cOutdoors& out, int base_x, int base_y, int x, int y) {
	if(x < 0 || y < 0 || x >= int(out.max_dim()) || y >= int(out.max_dim())) return;
	int wx = base_x + x, wy = base_y + y;
	role here = role_at(params, wx, wy);
	out.roads[x][y] = true;
	const terrain_palette& pal = params.palette;
	ter_num_t ground = pick(pal.grass, pick(pal.ground, out.terrain[x][y]));
	// Every road tile must be walkable, or a town at its end is sealed. A river
	// or the sea gets a bridge/ford; mountains and woods are cut through.
	if(here == role::RIVER || here == role::DEEP_WATER || here == role::SHALLOW_WATER) {
		out.terrain[x][y] = pick(pal.bridge, pick(pal.shore, ground));
	} else if(here == role::MOUNTAINS || here == role::FOREST || here == role::POISON) {
		out.terrain[x][y] = ground;
	}
}

namespace {
/// Majority filter over roles: replace a tile by the role most of its neighbours
/// share, so isolated single tiles don't survive. Deterministic, and only ever
/// picks a role that is already present.
void smooth_roles(std::vector<std::vector<role>>& roles, int passes) {
	if(passes <= 0) return;
	size_t dim = roles.size();
	std::vector<std::vector<role>> snapshot = roles;
	for(int pass = 0; pass < passes; pass++) {
		for(size_t x = 0; x < dim; x++)
			for(size_t y = 0; y < dim; y++)
				snapshot[x][y] = roles[x][y];
		for(size_t y = 1; y + 1 < dim; y++) {
			for(size_t x = 1; x + 1 < dim; x++) {
				std::map<role, int> counts;
				counts[snapshot[x][y]] += 2;  // the tile itself counts double
				for(int dy = -1; dy <= 1; dy++)
					for(int dx = -1; dx <= 1; dx++)
						if(dx || dy) counts[snapshot[x + dx][y + dy]]++;
				role best = snapshot[x][y];
				int best_count = counts[best];
				for(const auto& [r, count] : counts) {
					if(count > best_count) {
						best = r;
						best_count = count;
					}
				}
				// Only change on a clear majority, so real coastlines survive.
				if(best_count >= 6) roles[x][y] = best;
			}
		}
	}
}
} // namespace

void generate_sector(const world_params& params, cOutdoors& out, location sector) {
	unsigned size = params.sector_size ? params.sector_size : unsigned(out.max_dim());
	size = std::min<unsigned>(size, unsigned(out.max_dim()));
	int base_x = sector.x * int(size), base_y = sector.y * int(size);
	std::vector<std::vector<role>> roles(size, std::vector<role>(size));
	for(unsigned y = 0; y < size; y++)
		for(unsigned x = 0; x < size; x++)
			roles[x][y] = role_at(params, base_x + int(x), base_y + int(y));
	smooth_roles(roles, params.smoothing);
	for(unsigned y = 0; y < size; y++)
		for(unsigned x = 0; x < size; x++)
			out.terrain[x][y] = role_terrain_trim(params, roles[x][y], base_x + int(x), base_y + int(y), &roles, int(x), int(y));

	if(params.layer == world_layer::UNDERGROUND) return;
	if(!params.generate_roads) return;

	// Roads run from each crossing edge to the sector's hub (its town, or the
	// middle when it has none). Whether an edge is crossed is decided by the pair
	// of sectors, so a neighbour draws a road to exactly the same tile.
	int mid = int(size) / 2;
	location hub = hub_of(params, sector);
	if(hub.x < 0) hub = {mid, mid};
	// The hub is where roads and the town entrance meet; make sure smoothing did
	// not turn it into water.
	if(hub.x >= 0 && hub.x < int(size) && hub.y >= 0 && hub.y < int(size))
		out.terrain[hub.x][hub.y] = pick(params.palette.grass, pick(params.palette.ground, out.terrain[hub.x][hub.y]));
	bool laid_road = false;
	for(int dir : {DIR_N, DIR_E, DIR_S, DIR_W}) {
		if(!road_crossing(params, sector, dir)) continue;
		location edge = edge_midpoint(params, dir);
		std::vector<location> path = land_path(params, sector, edge, hub);
		if(path.empty()) continue;
		for(location step : path) lay_road(params, out, base_x, base_y, step.x, step.y);
		laid_road = true;
	}
	// A town with no road at all cannot be reached. Force one to the nearest
	// walkable edge, even if the edge-pair roll declined a crossing.
	if(!laid_road && (params.force_town || has_town(params, sector))) {
		for(int dir : {DIR_N, DIR_E, DIR_S, DIR_W}) {
			location edge = edge_midpoint(params, dir);
			if(!edge_is_land(params, sector, dir)) continue;
			std::vector<location> path = land_path(params, sector, edge, hub);
			if(path.empty()) continue;
			for(location step : path) lay_road(params, out, base_x, base_y, step.x, step.y);
			break;
		}
	}
}

// ---------------------------------------------------------------------------
// Towns
// ---------------------------------------------------------------------------

namespace {
enum class town_style { VILLAGE, FORT, PORT, FOREST, FARM };

town_style style_of(const world_params& params, location sector) {
	unsigned size = params.sector_size ? params.sector_size : 48;
	int base_x = sector.x * int(size), base_y = sector.y * int(size);
	int cx = base_x + int(size) / 2, cy = base_y + int(size) / 2;
	bool water = false, mountain = false;
	int radius = int(size) / 2;
	for(int dy = -radius; dy <= radius; dy += 4) {
		for(int dx = -radius; dx <= radius; dx += 4) {
			double h = elevation(params, cx + dx, cy + dy);
			if(h < params.shore_level) water = true;
			if(h > params.mountain_level) mountain = true;
		}
	}
	if(water) return town_style::PORT;
	if(mountain) return town_style::FORT;
	if(moisture(params, cx, cy) > params.forest_moisture) return town_style::FOREST;
	return town_style::FARM;
}

std::string town_name_for(const endless_rules& rules, const world_params& params, location sector) {
	if(rules.town_prefixes.empty() || rules.town_suffixes.empty()) {
		static const char* fallback[] = {"Haven", "Ford", "Keep", "Vale", "Wick", "Stead", "Moor", "Watch"};
		return fallback[size_t(sector_roll(params, sector, 90) * 8) % 8];
	}
	std::string pre = rules.town_prefixes[size_t(sector_roll(params, sector, 91) * rules.town_prefixes.size()) % rules.town_prefixes.size()];
	std::string suf = rules.town_suffixes[size_t(sector_roll(params, sector, 92) * rules.town_suffixes.size()) % rules.town_suffixes.size()];
	return pre + suf;
}

const endless_rules& rules_of(const world_params& params) {
	return params.rules ? *params.rules : current_endless_rules();
}

bool name_decorative(const std::string& name) {
	static const char* skip[] = {"special", "w.", " with ", "secret", "locked", "open ",
		"crack", "moldy", "rune", "trophy", "painting", "window", "portcullis"};
	std::string n = lower(name);
	for(const char* s : skip)
		if(n.find(s) != std::string::npos) return true;
	return false;
}

bool name_underground(const std::string& name) {
	std::string n = lower(name);
	return n.find("cave") != std::string::npos || n.find("cavern") != std::string::npos ||
		n.find("underground") != std::string::npos || n.find("stalagmite") != std::string::npos ||
		n.find("mushroom") != std::string::npos;
}

bool name_matches(const std::string& name, const std::vector<std::string>& patterns) {
	if(patterns.empty()) return false;
	std::string n = lower(name);
	for(const std::string& p : patterns)
		if(!p.empty() && n.find(p) != std::string::npos) return true;
	return false;
}

/// Build a palette by matching the template scenario's terrain *names* and
/// properties. This is the BoE-specific part of Endless: ids are per-scenario, so
/// a curated id list cannot work, but the families ("Grass", "Tree", "Cave Wall")
/// are consistent across scenarios.
struct role_lists {
	std::vector<ter_num_t> grass, shore, forest, hills, mountains;
	std::vector<ter_num_t> deep_water, shallow_water, river;
	std::vector<ter_num_t> ground, street, floor, wall, tree, town_water;
	std::vector<ter_num_t> rock, cavern;
	std::vector<ter_num_t> bridge, poison, cave_entrance, town_marker, sign, wall_sign;
};
} // namespace

terrain_palette palette_from_scenario(const cScenario& scen, const endless_rules& rules) {
	// Terrain types are shared between outdoor and town maps, so the same scenario
	// contains both "Grass" and "Cave Wall". Matching by family name and by
	// blocking behaviour is what keeps cave walls out of the surface palette.
	std::map<ter_num_t, size_t> outdoor_usage, town_usage;
	auto count_areas = [](const std::vector<const cArea*>& areas, std::map<ter_num_t, size_t>& into) {
		for(const cArea* area : areas) {
			if(!area) continue;
			for(size_t x = 0; x < area->max_dim(); x++)
				for(size_t y = 0; y < area->max_dim(); y++)
					into[area->terrain[x][y]]++;
		}
	};
	std::vector<const cArea*> outdoor_areas, town_areas;
	for(size_t x = 0; x < scen.outdoors.width(); x++)
		for(size_t y = 0; y < scen.outdoors.height(); y++)
			if(scen.outdoors[x][y]) outdoor_areas.push_back(scen.outdoors[x][y]);
	for(cTown* town : scen.towns)
		if(town) town_areas.push_back(town);
	count_areas(outdoor_areas, outdoor_usage);
	count_areas(town_areas, town_usage);

	auto usage_of = [&](ter_num_t ter) {
		return (outdoor_usage.count(ter) ? outdoor_usage[ter] : 0) +
			(town_usage.count(ter) ? town_usage[ter] : 0);
	};
	auto sorted = [&](std::vector<ter_num_t>& list) {
		std::stable_sort(list.begin(), list.end(), [&](ter_num_t a, ter_num_t b) {
			return usage_of(a) > usage_of(b);
		});
	};
	auto town_sorted = [&](std::vector<ter_num_t>& list) {
		std::stable_sort(list.begin(), list.end(), [&](ter_num_t a, ter_num_t b) {
			size_t ua = town_usage.count(a) ? town_usage[a] : 0;
			size_t ub = town_usage.count(b) ? town_usage[b] : 0;
			return ua > ub;
		});
	};

	role_lists found;
	auto add_unique = [](std::vector<ter_num_t>& list, ter_num_t ter) {
		if(std::find(list.begin(), list.end(), ter) == list.end()) list.push_back(ter);
	};
	auto classify = [&](ter_num_t ter) {
		if(size_t(ter) >= scen.ter_types.size()) return;
		const cTerrain& t = scen.ter_types[ter];
		std::string name = t.name;
		bool deco = name_decorative(name);
		bool solid = t.blockage == eTerObstruct::BLOCK_MOVE_AND_SIGHT ||
			t.blockage == eTerObstruct::BLOCK_MOVE_AND_SHOOT;
		bool water = t.blockage == eTerObstruct::BLOCK_MOVE;
		bool clear = t.blockage == eTerObstruct::CLEAR;
		bool sight = t.blockage == eTerObstruct::BLOCK_SIGHT;
		if(!deco && !name_underground(name) && name_matches(name, rules.match.grass) && (clear || sight))
			add_unique(found.grass, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.shore) && (clear || sight))
			add_unique(found.shore, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.forest))
			add_unique(found.forest, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.hills) && (clear || sight))
			add_unique(found.hills, ter);
		if(!deco && name_matches(name, rules.match.mountains) && (solid || sight))
			add_unique(found.mountains, ter);
		if(name_matches(name, rules.match.deep_water) && water)
			add_unique(found.deep_water, ter);
		if(name_matches(name, rules.match.shallow_water) && water)
			add_unique(found.shallow_water, ter);
		if(name_matches(name, rules.match.river) && water)
			add_unique(found.river, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.ground) && (clear || sight))
			add_unique(found.ground, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.street) && clear)
			add_unique(found.street, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.floor) && clear)
			add_unique(found.floor, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.wall) && solid)
			add_unique(found.wall, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.tree))
			add_unique(found.tree, ter);
		if(!deco && !name_underground(name) && name_matches(name, rules.match.town_water) && (water || clear))
			add_unique(found.town_water, ter);
		if(!deco && name_matches(name, rules.match.rock) && solid)
			add_unique(found.rock, ter);
		if(!deco && name_matches(name, rules.match.cavern) && (clear || sight))
			add_unique(found.cavern, ter);
		if(name_matches(name, rules.match.bridge) || t.special == eTerSpec::BRIDGE)
			add_unique(found.bridge, ter);
		if(name_matches(name, rules.match.poison) || t.special == eTerSpec::DANGEROUS)
			add_unique(found.poison, ter);
		if(name_matches(name, rules.match.cave_entrance) || t.special == eTerSpec::TOWN_ENTRANCE)
			add_unique(found.cave_entrance, ter);
		if(name_matches(name, rules.match.town_marker) && t.special == eTerSpec::TOWN_ENTRANCE)
			add_unique(found.town_marker, ter);
		if(t.special == eTerSpec::IS_A_SIGN) {
			if(t.trim_type == eTrimType::WALL) add_unique(found.wall_sign, ter);
			else add_unique(found.sign, ter);
		} else if(name_matches(name, rules.match.sign)) {
			add_unique(found.sign, ter);
		}
		if(name_matches(name, rules.match.wall_sign) && t.trim_type == eTrimType::WALL)
			add_unique(found.wall_sign, ter);
	};
	for(size_t i = 0; i < scen.ter_types.size(); i++)
		classify(static_cast<ter_num_t>(i));

	// Sort by real usage so the most representative variant is first.
	for(auto* list : {&found.grass, &found.shore, &found.forest, &found.hills, &found.mountains,
			&found.deep_water, &found.shallow_water, &found.river,
			&found.rock, &found.cavern, &found.bridge, &found.poison,
			&found.cave_entrance, &found.town_marker, &found.sign, &found.wall_sign})
		sorted(*list);
	for(auto* list : {&found.ground, &found.street, &found.floor, &found.wall, &found.tree, &found.town_water})
		town_sorted(*list);

	// Outdoor signs should use the surface/wood sign art, not a statue or a
	// cave-floor sign. Prefer a sign whose ground type matches the grass.
	if(!found.sign.empty() && !found.grass.empty()) {
		auto surface_ground = scen.ter_types[found.grass.front()].ground_type;
		std::stable_sort(found.sign.begin(), found.sign.end(), [&](ter_num_t a, ter_num_t b) {
			bool sa = size_t(a) < scen.ter_types.size() && scen.ter_types[a].ground_type == surface_ground;
			bool sb = size_t(b) < scen.ter_types.size() && scen.ter_types[b].ground_type == surface_ground;
			return sa > sb;
		});
	}
	// A scenario with no terrain literally named "Sign" can still have a sign
	// special; fall back to any non-wall IS_A_SIGN terrain.
	if(found.sign.empty()) {
		for(size_t i = 0; i < scen.ter_types.size(); i++) {
			const cTerrain& t = scen.ter_types[i];
			if(t.special == eTerSpec::IS_A_SIGN && t.trim_type != eTrimType::WALL)
				add_unique(found.sign, static_cast<ter_num_t>(i));
		}
	}

	// BoE forests are a mix of blocking trees and walkable shrubs. Prefer the
	// walkable ones so a generated forest does not disconnect the world.
	std::vector<ter_num_t> walkable_forest;
	for(ter_num_t ter : found.forest)
		if(size_t(ter) < scen.ter_types.size()) {
			auto b = scen.ter_types[ter].blockage;
			if(b == eTerObstruct::CLEAR || b == eTerObstruct::BLOCK_SIGHT || b == eTerObstruct::BLOCK_MONSTERS)
				walkable_forest.push_back(ter);
		}
	if(!walkable_forest.empty()) found.forest = walkable_forest;

	// Keep each terrain role within one "ground family". BoE's decorative
	// variants share a ground type, while a different ground type means different
	// trim art; mixing them makes edges that do not meet. Trim variants (e.g.
	// Mountains s/n/e/w) are deliberately kept: they have the same ground type
	// and are how the authored maps draw correct edges.
	auto family_filter = [&](std::vector<ter_num_t>& list) {
		if(list.size() < 2) return;
		ter_num_t primary = list.front();
		if(size_t(primary) >= scen.ter_types.size()) return;
		auto ground = scen.ter_types[primary].ground_type;
		std::vector<ter_num_t> kept;
		for(ter_num_t ter : list) {
			if(size_t(ter) >= scen.ter_types.size()) continue;
			if(scen.ter_types[ter].ground_type == ground) kept.push_back(ter);
		}
		if(!kept.empty()) list = kept;
	};
	for(auto* list : {&found.grass, &found.shore, &found.forest, &found.hills, &found.mountains,
			&found.deep_water, &found.shallow_water, &found.river, &found.ground, &found.street,
			&found.floor, &found.wall, &found.tree, &found.town_water, &found.rock, &found.cavern,
			&found.poison})
		family_filter(*list);

	terrain_palette pal = rules.palette;
	auto use = [&](std::vector<ter_num_t>& into, const std::vector<ter_num_t>& from) {
		if(into.empty() && !from.empty()) into = from;
	};
	use(pal.grass, found.grass);
	use(pal.shore, found.shore);
	use(pal.forest, found.forest);
	use(pal.hills, found.hills);
	use(pal.mountains, found.mountains);
	use(pal.deep_water, found.deep_water);
	use(pal.shallow_water, found.shallow_water);
	use(pal.river, found.river);
	use(pal.ground, found.ground);
	use(pal.street, found.street);
	use(pal.floor, found.floor);
	use(pal.wall, found.wall);
	use(pal.tree, found.tree);
	use(pal.town_water, found.town_water);
	use(pal.rock, found.rock);
	use(pal.cavern, found.cavern);
	use(pal.bridge, found.bridge);
	use(pal.poison, found.poison);
	use(pal.cave_entrance, found.cave_entrance);
	use(pal.town_marker, found.town_marker);
	use(pal.sign, found.sign);
	use(pal.wall_sign, found.wall_sign);

	// Fallbacks. The generated world must never contain an invalid terrain id.
	auto first_of = [](const std::vector<ter_num_t>& a, const std::vector<ter_num_t>& b,
			const std::vector<ter_num_t>& c) -> std::vector<ter_num_t> {
		if(!a.empty()) return a;
		if(!b.empty()) return b;
		if(!c.empty()) return c;
		return {};
	};
	if(pal.grass.empty()) {
		for(size_t i = 0; i < scen.ter_types.size(); i++) {
			if(scen.ter_types[i].blockage == eTerObstruct::CLEAR) {
				pal.grass.push_back(static_cast<ter_num_t>(i));
				break;
			}
		}
	}
	if(pal.grass.empty() && !scen.ter_types.empty()) pal.grass.push_back(0);
	if(pal.shore.empty()) pal.shore = pal.grass;
	if(pal.forest.empty()) pal.forest = pal.grass;
	if(pal.hills.empty()) pal.hills = pal.grass;
	if(pal.mountains.empty()) pal.mountains = pal.hills;
	if(pal.deep_water.empty()) pal.deep_water = first_of(found.river, found.shallow_water, pal.grass);
	if(pal.shallow_water.empty()) pal.shallow_water = first_of(found.river, pal.deep_water, pal.grass);
	if(pal.river.empty()) pal.river = pal.shallow_water;
	if(pal.ground.empty()) pal.ground = pal.grass;
	if(pal.street.empty()) pal.street = pal.ground;
	if(pal.floor.empty()) pal.floor = pal.ground;
	if(pal.wall.empty()) pal.wall = pal.mountains;
	if(pal.tree.empty()) pal.tree = pal.forest;
	if(pal.town_water.empty()) pal.town_water = pal.shallow_water;
	if(pal.rock.empty()) pal.rock = pal.wall;
	if(pal.cavern.empty()) pal.cavern = pal.floor;
	if(pal.bridge.empty()) pal.bridge = first_of(found.bridge, pal.shore, pal.grass);
	if(pal.poison.empty()) pal.poison = pal.forest;
	if(pal.cave_entrance.empty()) pal.cave_entrance = pal.mountains;
	if(pal.town_marker.empty()) pal.town_marker = pal.ground;
	if(pal.sign.empty()) pal.sign = pal.grass;
	if(pal.wall_sign.empty()) pal.wall_sign = pal.sign;

	// A wall that is the same terrain as the ground is not a wall: every tile
	// would read as blocked. Fall back to any solid terrain the scenario has.
	if(!pal.wall.empty() && !pal.ground.empty() && pal.wall.front() == pal.ground.front()) {
		pal.wall.clear();
		for(size_t i = 0; i < scen.ter_types.size(); i++) {
			switch(scen.ter_types[i].blockage) {
				case eTerObstruct::BLOCK_MOVE_AND_SIGHT:
				case eTerObstruct::BLOCK_MOVE_AND_SHOOT:
					pal.wall.push_back(static_cast<ter_num_t>(i));
					break;
				default:
					break;
			}
			if(!pal.wall.empty()) break;
		}
		if(pal.wall.empty()) pal.wall = pal.mountains;
	}
	if(pal.rock.empty()) pal.rock = pal.wall;
	if(std::getenv("BOE_DEBUG_OUTDOOR_STATS")) {
		auto dump = [&](const char* label, const std::vector<ter_num_t>& list) {
			std::cerr << "[endless] " << label << ":";
			for(size_t i = 0; i < list.size() && i < 4; i++) {
				ter_num_t ter = list[i];
				std::cerr << " " << int(ter) << "("
					<< (size_t(ter) < scen.ter_types.size() ? scen.ter_types[ter].name : "?") << ")";
			}
			std::cerr << std::endl;
		};
		std::cerr << "[endless] palette from " << outdoor_areas.size() << " outdoor / "
			<< town_areas.size() << " town maps" << std::endl;
		dump("grass", pal.grass);
		dump("shore", pal.shore);
		dump("forest", pal.forest);
		dump("hills", pal.hills);
		dump("mountains", pal.mountains);
		dump("deep-water", pal.deep_water);
		dump("shallow-water", pal.shallow_water);
		dump("river", pal.river);
		dump("ground", pal.ground);
		dump("street", pal.street);
		dump("floor", pal.floor);
		dump("wall", pal.wall);
		dump("tree", pal.tree);
		dump("rock", pal.rock);
		dump("cavern", pal.cavern);
		dump("bridge", pal.bridge);
		dump("poison", pal.poison);
		dump("cave-entrance", pal.cave_entrance);
		dump("town-marker", pal.town_marker);
		dump("sign", pal.sign);
		dump("wall-sign", pal.wall_sign);
	}
	return pal;
}

terrain_palette palette_from_scenario(const cScenario& scen) {
	return palette_from_scenario(scen, current_endless_rules());
}

// ---------------------------------------------------------------------------
// Town layout
// ---------------------------------------------------------------------------

namespace {
struct town_plan {
	std::vector<location> doorways;
	std::vector<rectangle> buildings;
	std::vector<std::string> building_names;
	location start_inside = {-1, -1};
	town_style style = town_style::VILLAGE;
};

void set_tile(cTown& town, int x, int y, ter_num_t ter) {
	if(x >= 0 && y >= 0 && size_t(x) < town.max_dim() && size_t(y) < town.max_dim())
		town.terrain[x][y] = ter;
}

std::string building_name(const world_params& params, location sector, int index, town_style style) {
	static const char* common[] = {"House", "Hovel", "Cottage", "Store", "Workshop", "Storehouse", "Inn", "Hall"};
	static const char* fort[] = {"Barracks", "Armory", "Watchtower", "Guardhouse", "Officer's Quarters", "Storehouse"};
	static const char* port[] = {"Warehouse", "Fishmonger", "Sailmaker", "Dockhouse", "Chandler", "Tavern"};
	static const char* forest[] = {"Woodcutter's Hut", "Charcoal Burner", "Hunter's Lodge", "Sawmill", "Herbalist", "Storehouse"};
	static const char* farm[] = {"Farmhouse", "Granary", "Mill", "Stable", "Smithy", "Barn"};
	const char** list = common;
	int count = 8;
	switch(style) {
		case town_style::FORT: list = fort; count = 6; break;
		case town_style::PORT: list = port; count = 6; break;
		case town_style::FOREST: list = forest; count = 6; break;
		case town_style::FARM: list = farm; count = 6; break;
		default: break;
	}
	int pick_index = int(sector_roll(params, sector, 400 + index) * count) % count;
	return list[pick_index];
}
} // namespace

std::vector<location> generate_town(const world_params& params, cTown& town, location sector, location* start_inside) {
	town_plan plan;
	unsigned size = params.town_size ? params.town_size : 32;
	size = std::max(16u, size);
	const terrain_palette& pal = params.palette;
	ter_num_t ground = pick(pal.ground, pick(pal.grass, 0));
	ter_num_t street = pick(pal.street, ground);
	ter_num_t wall = pick(pal.wall, pick(pal.mountains, street));
	ter_num_t floor = pick(pal.floor, ground);
	ter_num_t tree = pick(pal.tree, pick(pal.forest, ground));
	ter_num_t town_water = pick(pal.town_water, pick(pal.shallow_water, ground));
	const bool have_wall = wall != ground && wall != floor && wall != street;
	const bool have_tree = tree != ground;
	const bool have_water = town_water != ground && town_water != street;

	unsigned dim = std::min<unsigned>(size, unsigned(town.max_dim()));
	plan.style = style_of(params, sector);
	const endless_rules& rules = rules_of(params);

	// The town proper is inset from the map edge. The margin is outdoor-looking
	// terrain, and stepping outside `in_town_rect` is what triggers the
	// leave-town teleport (the same scheme authored BoE towns use).
	unsigned margin = params.town_margin ? params.town_margin : 4;
	margin = std::min<unsigned>(margin, std::max(2u, (dim > 12 ? (dim - 8) / 2 : 2u)));
	const int inner_left = int(margin), inner_top = int(margin);
	const int inner_right = int(dim) - 1 - int(margin);
	const int inner_bottom = int(dim) - 1 - int(margin);

	for(unsigned y = 0; y < dim; y++)
		for(unsigned x = 0; x < dim; x++)
			town.terrain[x][y] = ground;

	// Fill the margin with the landscape around the town, so the view outside the
	// town proper is not a flat green border.
	{
		unsigned sector_size = params.sector_size ? params.sector_size : 48;
		location site = candidate_site(params, sector);
		if(site.x < 0) site = {int(sector_size) / 2, int(sector_size) / 2};
		int base_x = sector.x * int(sector_size), base_y = sector.y * int(sector_size);
		for(unsigned y = 0; y < dim; y++) {
			for(unsigned x = 0; x < dim; x++) {
				if(int(x) >= inner_left && int(x) <= inner_right &&
						int(y) >= inner_top && int(y) <= inner_bottom) continue;
				int wx = base_x + site.x + (int(x) - int(dim) / 2);
				int wy = base_y + site.y + (int(y) - int(dim) / 2);
				town.terrain[x][y] = tile_terrain(params, wx, wy);
			}
		}
	}

	// Roads: a main cross, plus quarter roads in larger towns. A little jitter
	// keeps every town from looking like the same grid.
	int jitter_x = int(sector_roll(params, sector, 70) * 5) - 2;
	int jitter_y = int(sector_roll(params, sector, 71) * 5) - 2;
	int main_x = std::clamp(int(dim) / 2 + jitter_x, inner_left + 2, inner_right - 2);
	int main_y = std::clamp(int(dim) / 2 + jitter_y, inner_top + 2, inner_bottom - 2);
	std::vector<std::pair<int, int>> hroads, vroads;
	hroads.push_back({main_y, 2});
	vroads.push_back({main_x, 2});
	if(dim >= 40) {
		hroads.push_back({std::clamp(int(dim) / 4, inner_left + 1, inner_right - 1), 1});
		hroads.push_back({std::clamp(3 * int(dim) / 4, inner_left + 1, inner_right - 1), 1});
		vroads.push_back({std::clamp(int(dim) / 4, inner_top + 1, inner_bottom - 1), 1});
		vroads.push_back({std::clamp(3 * int(dim) / 4, inner_top + 1, inner_bottom - 1), 1});
	}
	std::vector<std::vector<bool>> is_road(dim, std::vector<bool>(dim, false));
	auto pave = [&](int x, int y) {
		if(x < 0 || y < 0 || x >= int(dim) || y >= int(dim)) return;
		set_tile(town, x, y, street);
		is_road[x][y] = true;
	};
	for(auto [y, w] : hroads)
		for(int x = inner_left; x <= inner_right; x++)
			for(int dy = 0; dy < w; dy++) pave(x, y + dy);
	for(auto [x, w] : vroads)
		for(int y = inner_top; y <= inner_bottom; y++)
			for(int dx = 0; dx < w; dx++) pave(x + dx, y);

	// A small plaza near the crossing, with a well or fountain if the town has
	// water art.
	int plaza_x = main_x + 3, plaza_y = main_y + 3;
	if(plaza_x + 2 < inner_right && plaza_y + 2 < inner_bottom) {
		for(int dy = -2; dy <= 2; dy++)
			for(int dx = -2; dx <= 2; dx++)
				pave(plaza_x + dx, plaza_y + dy);
		if(have_water) set_tile(town, plaza_x, plaza_y, town_water);
	}

	// Buildings are placed along the roads, with varied sizes and gaps. This is
	// closer to how BoE towns are drawn than a uniform grid of identical blocks.
	std::vector<std::vector<bool>> used(dim, std::vector<bool>(dim, false));
	auto fits = [&](int x0, int y0, int w, int h) {
		if(x0 < inner_left + 1 || y0 < inner_top + 1 || x0 + w > inner_right || y0 + h > inner_bottom) return false;
		// The footprint may not sit on a road or water...
		for(int y = y0; y < y0 + h; y++)
			for(int x = x0; x < x0 + w; x++) {
				if(x < 0 || y < 0 || x >= int(dim) || y >= int(dim)) return false;
				if(is_road[x][y]) return false;
				if(have_water && town.terrain[x][y] == town_water) return false;
			}
		// ...and the one-tile gap between buildings must be clear, but it may
		// contain the road the building faces.
		for(int y = y0 - 1; y <= y0 + h; y++)
			for(int x = x0 - 1; x <= x0 + w; x++) {
				if(x < 0 || y < 0 || x >= int(dim) || y >= int(dim)) continue;
				if(used[x][y]) return false;
			}
		return true;
	};
	auto build = [&](int x0, int y0, int w, int h, int door_side, int index) {
		if(!fits(x0, y0, w, h)) return false;
		for(int y = y0 - 1; y <= y0 + h; y++)
			for(int x = x0 - 1; x <= x0 + w; x++)
				if(x >= 0 && y >= 0 && x < int(dim) && y < int(dim)) used[x][y] = true;
		for(int y = y0; y < y0 + h; y++)
			for(int x = x0; x < x0 + w; x++)
				set_tile(town, x, y, have_wall ? wall : floor);
		for(int y = y0 + 1; y < y0 + h - 1; y++)
			for(int x = x0 + 1; x < x0 + w - 1; x++)
				set_tile(town, x, y, floor);
		int mid_x = x0 + w / 2, mid_y = y0 + h / 2;
		location door;
		switch(door_side) {
			case 0: door = {mid_x, y0}; break;
			case 1: door = {x0 + w - 1, mid_y}; break;
			case 2: door = {mid_x, y0 + h - 1}; break;
			default: door = {x0, mid_y}; break;
		}
		set_tile(town, door.x, door.y, floor);
		plan.doorways.push_back(door);
		plan.buildings.push_back(rectangle(y0, x0, y0 + h - 1, x0 + w - 1));
		plan.building_names.push_back(building_name(params, sector, index, plan.style));
		if(plan.start_inside.x < 0 && x0 + 2 < x0 + w - 1 && y0 + 2 < y0 + h - 1)
			plan.start_inside = {x0 + 2, y0 + 2};
		return true;
	};

	int index = 0;
	auto along_h = [&](int y, int width) {
		for(int x = inner_left + 1; x + 4 < inner_right;) {
			int w = params.building_min + int(sector_roll(params, sector, 500 + index) *
				double(std::max(1, params.building_max - params.building_min + 1)));
			w = std::clamp(w, params.building_min, params.building_max);
			int h = params.building_min + int(sector_roll(params, sector, 600 + index) *
				double(std::max(1, params.building_max - params.building_min + 1)));
			h = std::clamp(h, params.building_min, params.building_max);
			if(sector_roll(params, sector, 700 + index) < 0.82)
				build(x, y - h, w, h, 2, index);
			index++;
			if(sector_roll(params, sector, 800 + index) < 0.82) {
				int h2 = params.building_min + int(sector_roll(params, sector, 900 + index) *
					double(std::max(1, params.building_max - params.building_min + 1)));
				h2 = std::clamp(h2, params.building_min, params.building_max);
				build(x, y + width, w, h2, 0, index);
			}
			index++;
			x += w + 2 + int(sector_roll(params, sector, 1000 + index) * 3);
		}
	};
	auto along_v = [&](int x, int width) {
		for(int y = inner_top + 1; y + 4 < inner_bottom;) {
			int h = params.building_min + int(sector_roll(params, sector, 1100 + index) *
				double(std::max(1, params.building_max - params.building_min + 1)));
			h = std::clamp(h, params.building_min, params.building_max);
			int w = params.building_min + int(sector_roll(params, sector, 1200 + index) *
				double(std::max(1, params.building_max - params.building_min + 1)));
			w = std::clamp(w, params.building_min, params.building_max);
			if(sector_roll(params, sector, 1300 + index) < 0.82)
				build(x - w, y, w, h, 1, index);
			index++;
			if(sector_roll(params, sector, 1400 + index) < 0.82)
				build(x + width, y, w, h, 3, index);
			index++;
			y += h + 2 + int(sector_roll(params, sector, 1500 + index) * 3);
		}
	};
	for(auto [y, w] : hroads) along_h(y, w);
	for(auto [x, w] : vroads) along_v(x, w);

	// If the roads left no room for a building, place one in the largest open
	// area so there is always somewhere to start.
	if(plan.start_inside.x < 0) {
		for(int y = inner_top + 1; y + params.building_min < inner_bottom && plan.start_inside.x < 0; y += 3)
			for(int x = inner_left + 1; x + params.building_min < inner_right && plan.start_inside.x < 0; x += 3)
				if(build(x, y, params.building_min + 1, params.building_min + 1, 2, index++))
					break;
	}
	if(plan.start_inside.x < 0)
		plan.start_inside = {main_x + 1, main_y + 1};

	// Decoration: trees and ponds in open ground, away from roads and buildings.
	for(int y = inner_top + 1; y + 2 < inner_bottom; y++) {
		for(int x = inner_left + 1; x + 2 < inner_right; x++) {
			if(used[x][y] || is_road[x][y]) continue;
			double roll = sector_roll(params, sector, 2000 + int(x * 31 + y * 17));
			if(have_tree && roll < 0.10) set_tile(town, x, y, tree);
			else if(have_water && roll > 0.985) set_tile(town, x, y, town_water);
		}
	}

	// A walled fort (or a larger town) gets a perimeter wall with gates where the
	// main roads leave. Open villages keep their natural edges.
	bool walled = have_wall && (plan.style == town_style::FORT ||
		(dim >= 40 && sector_roll(params, sector, 2100) < 0.35));
	if(walled) {
		for(int i = inner_left; i <= inner_right; i++) {
			set_tile(town, i, inner_top, wall);
			set_tile(town, i, inner_bottom, wall);
		}
		for(int i = inner_top; i <= inner_bottom; i++) {
			set_tile(town, inner_left, i, wall);
			set_tile(town, inner_right, i, wall);
		}
		for(int d = -1; d <= 1; d++) {
			set_tile(town, main_x + d, inner_top, street);
			set_tile(town, main_x + d, inner_bottom, street);
			set_tile(town, inner_left, main_y + d, street);
			set_tile(town, inner_right, main_y + d, street);
		}
	}

	// A short road/path leaving each gate through the margin, so the way out is
	// visible and the tile just outside the town proper is walkable.
	for(int d = -1; d <= 1; d++) {
		for(int i = 1; i <= 2; i++) {
			set_tile(town, main_x + d, inner_top - i, ground);
			set_tile(town, main_x + d, inner_bottom + i, ground);
			set_tile(town, inner_left - i, main_y + d, ground);
			set_tile(town, inner_right + i, main_y + d, ground);
		}
	}
	for(int i = 1; i <= 3; i++) {
		set_tile(town, main_x, inner_top - i, street);
		set_tile(town, main_x, inner_bottom + i, street);
		set_tile(town, inner_left - i, main_y, street);
		set_tile(town, inner_right + i, main_y, street);
	}

	// Town metadata.
	town.name = town_name_for(rules, params, sector);
	town.in_town_rect = {short(inner_top), short(inner_left), short(inner_bottom), short(inner_right)};
	town.start_locs[0] = {main_x, inner_top + 1};
	town.start_locs[1] = {inner_right - 1, main_y};
	town.start_locs[2] = {main_x, inner_bottom - 1};
	town.start_locs[3] = {inner_left + 1, main_y};
	town.lighting_type = LIGHT_NORMAL;
	town.difficulty = 1 + int(sector_roll(params, sector, 2200) * 3);

	// Building names are visible when looking around, like an authored town.
	for(size_t i = 0; i < plan.buildings.size(); i++) {
		const rectangle& b = plan.buildings[i];
		town.area_desc.push_back(info_rect_t(b.top, b.left, b.bottom, b.right, plan.building_names[i]));
	}

	// Signs on some building walls. They are readable when looked at, and give
	// the town a lived-in feel without needing conversation.
	if(!pal.wall_sign.empty()) {
		for(size_t i = 0; i < plan.doorways.size() && i < 4; i++) {
			location door = plan.doorways[i];
			location sign = {door.x + 1, door.y};
			if(sign.x >= int(dim) - 1) sign = {door.x - 1, door.y};
			if(sign.x < 1 || sign.x >= int(dim) - 1) continue;
			if(town.terrain[sign.x][sign.y] != wall) continue;
			set_tile(town, sign.x, sign.y, pick(pal.wall_sign, wall));
			town.sign_locs.push_back(sign_loc_t(sign.x, sign.y, plan.building_names[i]));
		}
	}

	if(start_inside) *start_inside = plan.start_inside;
	return plan.doorways;
}

void add_town_entrance(const world_params& params, cOutdoors& out, location sector, int town_index) {
	location site = town_site(params, sector);
	if(site.x < 0) site = hub_of(params, sector);
	if(site.x < 0) site = {int(out.max_dim()) / 2, int(out.max_dim()) / 2};
	out.city_locs.push_back(spec_loc_t(site.x, site.y, town_index));
}

// ---------------------------------------------------------------------------
// Shops and town furnishing
// ---------------------------------------------------------------------------

namespace {
enum class shop_kind { GENERAL, WEAPON, ARMOUR, HEALER, MAGIC, ALCHEMY, FOOD };

bool item_is(eItemType v, std::initializer_list<eItemType> types) {
	for(eItemType t : types)
		if(v == t) return true;
	return false;
}

int add_shop_of_kind(cScenario& scen, const cScenario& src, shop_kind kind, double roll) {
	auto next_name = [&](const char* base) {
		return std::string(base);
	};
	if(kind == shop_kind::HEALER) {
		cShop shop(eShopType::ALLOW_DEAD, eShopPrompt::HEALING, 41, 0, next_name("Temple"));
		shop.addSpecial(eShopItemType::HEAL_WOUNDS);
		shop.addSpecial(eShopItemType::CURE_POISON);
		shop.addSpecial(eShopItemType::CURE_DISEASE);
		shop.addSpecial(eShopItemType::CURE_ACID);
		shop.addSpecial(eShopItemType::CURE_PARALYSIS);
		shop.addSpecial(eShopItemType::REMOVE_CURSE);
		shop.addSpecial(eShopItemType::RAISE_DEAD);
		shop.addSpecial(eShopItemType::RESURRECT);
		scen.shops.push_back(std::move(shop));
		return int(scen.shops.size()) - 1;
	}
	if(kind == shop_kind::ALCHEMY) {
		int recipes = int(current_ruleset().alchemy().size());
		if(recipes == 0) return add_shop_of_kind(scen, src, shop_kind::GENERAL, roll);
		try {
			cShop shop(eShopType::ALLOW_DEAD, eShopPrompt::ALCHEMY, 43, 0, next_name("Apothecary"));
			for(int i = 0; i < 6 && i < recipes; i++)
				shop.addSpecial(eShopItemType::ALCHEMY, i);
			scen.shops.push_back(std::move(shop));
			return int(scen.shops.size()) - 1;
		} catch(const std::exception&) {
			return add_shop_of_kind(scen, src, shop_kind::GENERAL, roll);
		}
	}
	if(kind == shop_kind::MAGIC) {
		int mage = int(current_ruleset().mage_slots);
		int priest = int(current_ruleset().priest_slots);
		if(mage == 0 && priest == 0) return add_shop_of_kind(scen, src, shop_kind::GENERAL, roll);
		try {
			cShop shop(eShopType::ALLOW_DEAD, eShopPrompt::MAGE, 43, 0, next_name("Arcana"));
			for(int i = 0; i < 5 && i < mage; i++) shop.addSpecial(eShopItemType::MAGE_SPELL, i);
			for(int i = 0; i < 3 && i < priest; i++) shop.addSpecial(eShopItemType::PRIEST_SPELL, i);
			scen.shops.push_back(std::move(shop));
			return int(scen.shops.size()) - 1;
		} catch(const std::exception&) {
			return add_shop_of_kind(scen, src, shop_kind::GENERAL, roll);
		}
	}
	// Item shops.
	std::string name = "Store";
	if(kind == shop_kind::WEAPON) name = "Smithy";
	else if(kind == shop_kind::ARMOUR) name = "Outfitter";
	else if(kind == shop_kind::FOOD) name = "Grocer";
	cShop shop(eShopType::ALLOW_DEAD, eShopPrompt::SHOPPING, kind == shop_kind::FOOD ? 42 : 0, 0,
		next_name(name.c_str()));
	std::vector<int> candidates;
	for(size_t i = 0; i < src.scen_items.size(); i++) {
		const cItem& item = src.scen_items[i];
		if(item.variety == eItemType::NO_ITEM || item.variety == eItemType::QUEST) continue;
		bool want = false;
		switch(kind) {
			case shop_kind::WEAPON:
				want = item_is(item.variety, {eItemType::ONE_HANDED, eItemType::TWO_HANDED, eItemType::BOW,
					eItemType::CROSSBOW, eItemType::ARROW, eItemType::BOLTS, eItemType::THROWN_MISSILE,
					eItemType::MISSILE_NO_AMMO});
				break;
			case shop_kind::ARMOUR:
				want = item_is(item.variety, {eItemType::ARMOR, eItemType::HELM, eItemType::SHIELD,
					eItemType::SHIELD_2, eItemType::GLOVES, eItemType::BOOTS, eItemType::PANTS,
					eItemType::RING, eItemType::NECKLACE});
				break;
			case shop_kind::FOOD:
				want = item.variety == eItemType::FOOD;
				break;
			case shop_kind::GENERAL:
				want = item.variety != eItemType::SPECIAL;
				break;
			default:
				break;
		}
		if(want) candidates.push_back(int(i));
	}
	if(candidates.empty()) {
		for(size_t i = 1; i < src.scen_items.size(); i++)
			if(src.scen_items[i].variety != eItemType::NO_ITEM) candidates.push_back(int(i));
	}
	if(candidates.empty()) return -1;
	size_t start = size_t(roll * candidates.size()) % candidates.size();
	size_t count = std::min<size_t>(8, candidates.size());
	for(size_t i = 0; i < count; i++) {
		size_t which = (start + i) % candidates.size();
		int index = candidates[which];
		cItem proto = src.scen_items[index];
		size_t qty = (kind == shop_kind::FOOD) ? cShop::INFINITE_AMOUNT : 4;
		shop.addItem(size_t(index), proto, qty);
	}
	scen.shops.push_back(std::move(shop));
	return int(scen.shops.size()) - 1;
}

bool walkable_town(const cTown& town, const world_params& params, location where) {
	if(where.x < 1 || where.y < 1 || where.x >= int(town.max_dim()) - 1 || where.y >= int(town.max_dim()) - 1)
		return false;
	ter_num_t ter = town.terrain[where.x][where.y];
	for(const auto* list : {&params.palette.ground, &params.palette.street, &params.palette.floor})
		for(ter_num_t t : *list)
			if(ter == t) return true;
	return false;
}
} // namespace

int add_shop(cScenario& scen, const cScenario& items_from, int first_item, int count) {
	cShop shop(eShopType::NORMAL, eShopPrompt::SHOPPING, 0, 0, "Generated Shop");
	for(int i = 0; i < count; i++) {
		int index = first_item + i;
		if(index < 0 || size_t(index) >= items_from.scen_items.size()) break;
		cItem proto = items_from.scen_items[index];
		if(proto.variety == eItemType::NO_ITEM) continue;
		shop.addItem(size_t(index), proto, 4);
	}
	scen.shops.push_back(std::move(shop));
	return int(scen.shops.size()) - 1;
}

void furnish_town(const world_params& params, cTown& town, location sector,
		cScenario& scen, int out_sector_index, const std::vector<location>& doorways,
		location* start_inside) {
	(void)out_sector_index;
	unsigned dim = unsigned(town.max_dim());
	auto roll = [&](int channel) { return sector_roll(params, sector, channel); };

	// Townsfolk: drawn from whatever monsters the scenario defines, preferring
	// the ones whose default attitude is friendly or docile. Monster 0 is the
	// party's own graphic and never appears as an NPC.
	if(scen.scen_monsters.size() > 1) {
		std::vector<size_t> townsfolk;
		for(size_t i = 1; i < scen.scen_monsters.size(); i++) {
			eAttitude attitude = scen.scen_monsters[i].default_attitude;
			if(attitude == eAttitude::DOCILE || attitude == eAttitude::FRIENDLY)
				townsfolk.push_back(i);
		}
		if(townsfolk.empty()) {
			for(size_t i = 1; i < scen.scen_monsters.size(); i++) townsfolk.push_back(i);
		}
		int count = params.npcs_min + int(roll(20) * double(std::max(1, params.npcs_max - params.npcs_min + 1)));
		for(int i = 0; i < count; i++) {
			size_t pick_index = townsfolk[size_t(roll(21 + i) * townsfolk.size()) % townsfolk.size()];
			location where;
			for(int attempt = 0; attempt < 64; attempt++) {
				where = {int(roll(30 + i * 8 + attempt) * (dim - 4)) + 1,
					int(roll(31 + i * 8 + attempt) * (dim - 4)) + 1};
				if(walkable_town(town, params, where)) break;
				where = {-1, -1};
			}
			if(where.x < 0) continue;
			cTownperson npc(where, mon_num_t(pick_index), scen.scen_monsters[pick_index]);
			npc.start_attitude = (roll(70 + i) < 0.75) ? eAttitude::FRIENDLY : eAttitude::DOCILE;
			npc.mobility = (roll(80 + i) < 0.35) ? 1 : 0;
			npc.personality = i % 8;
			town.creatures.push_back(npc);
		}
	}

	// A few preset items on open ground.
	if(!scen.scen_items.empty()) {
		int count = params.town_items_min + int(roll(40) * double(std::max(1, params.town_items_max - params.town_items_min + 1)));
		for(int i = 0; i < count; i++) {
			size_t item = 1 + size_t(roll(41 + i) * double(scen.scen_items.size() - 1));
			if(item >= scen.scen_items.size()) item = scen.scen_items.size() - 1;
			location where;
			for(int attempt = 0; attempt < 64; attempt++) {
				where = {int(roll(50 + i * 8 + attempt) * (dim - 4)) + 1,
					int(roll(51 + i * 8 + attempt) * (dim - 4)) + 1};
				if(walkable_town(town, params, where)) break;
				where = {-1, -1};
			}
			if(where.x < 0) continue;
			cItem proto = scen.scen_items[item];
			town.preset_items.push_back(cTown::cItem(where, item_num_t(item), proto));
		}
	}

	town.has_tavern = roll(60) < 0.6;

	// Shops in some of the buildings, active on their doorway tiles.
	int want_shops = std::min<int>(params.town_shops, int(doorways.size()));
	std::vector<int> order(doorways.size());
	for(size_t i = 0; i < order.size(); i++) order[i] = int(i);
	for(size_t i = order.size(); i > 1; i--) {
		size_t j = size_t(roll(100 + int(i)) * double(i)) % i;
		std::swap(order[i - 1], order[j]);
	}
	shop_kind kinds[] = {shop_kind::GENERAL, shop_kind::WEAPON, shop_kind::HEALER,
		shop_kind::ARMOUR, shop_kind::MAGIC, shop_kind::FOOD, shop_kind::ALCHEMY};
	int kinds_count = int(sizeof(kinds) / sizeof(kinds[0]));
	int kind_offset = int(roll(1200) * kinds_count) % kinds_count;
	int made = 0;
	for(size_t i = 0; i < order.size() && made < want_shops; i++) {
		int shop_index = add_shop_of_kind(scen, scen, kinds[(kind_offset + made) % kinds_count], roll(110 + int(i)));
		if(shop_index < 0) continue;
		cSpecial entry;
		entry.type = eSpecType::ENTER_SHOP;
		entry.ex1a = short(shop_index);
		entry.ex1b = 0;
		town.specials.push_back(entry);
		location door = doorways[size_t(order[i])];
		town.special_locs.push_back(spec_loc_t(door.x, door.y, short(town.specials.size() - 1)));
		// A sign beside the door names the shop.
		if(!params.palette.wall_sign.empty() && !params.palette.wall.empty()) {
			location sign = {door.x + 1, door.y};
			if(sign.x >= int(dim) - 1) sign = {door.x - 1, door.y};
			if(sign.x >= 1 && sign.x < int(dim) - 1 && town.terrain[sign.x][sign.y] == params.palette.wall.front()) {
				town.terrain[sign.x][sign.y] = params.palette.wall_sign.front();
				town.sign_locs.push_back(sign_loc_t(sign.x, sign.y, scen.shops[shop_index].getName()));
			}
		}
		made++;
	}

	// Make sure the party has a valid room to start in.
	location room = start_inside ? *start_inside : location{-1, -1};
	if(!walkable_town(town, params, room)) {
		room = {-1, -1};
		ter_num_t floor = pick(params.palette.floor, 0);
		for(unsigned y = 1; y < dim - 1 && room.x < 0; y++)
			for(unsigned x = 1; x < dim - 1 && room.x < 0; x++)
				if(town.terrain[x][y] == floor && walkable_town(town, params, {int(x), int(y)}))
					room = {int(x), int(y)};
	}
	if(room.x < 0) room = {int(dim) / 2, int(dim) / 2};
	if(start_inside) *start_inside = room;
}

// ---------------------------------------------------------------------------
// Whole-world assembly
// ---------------------------------------------------------------------------

location underground_sector(const endless_world& world, location surface_sector) {
	return {surface_sector.x + int(world.extent), surface_sector.y};
}

namespace {
world_params layer_params(const endless_world& world, world_layer layer, const endless_rules& rules) {
	world_params params;
	params.seed = world.seed;
	params.layer = layer;
	params.sector_size = world.sector_size;
	params.town_size = world.town_size ? world.town_size : rules.town_size;
	params.scale = rules.scale;
	params.roughness = rules.roughness;
	params.octaves = rules.octaves;
	params.smoothing = rules.smoothing;
	params.warp_scale = rules.warp_scale;
	params.warp_amount = rules.warp_amount;
	params.tree_threshold = rules.tree_threshold;
	params.tree_scale = rules.tree_scale;
	params.mountain_fraction = rules.mountain_fraction;
	params.hill_fraction = rules.hill_fraction;
	params.water_fraction = rules.water_fraction;
	params.sea_level = rules.sea_level;
	params.shore_level = rules.shore_level;
	params.hill_level = rules.hill_level;
	params.mountain_level = rules.mountain_level;
	params.forest_moisture = rules.forest_moisture;
	params.rivers = rules.rivers;
	params.river_width = rules.river_width;
	params.river_min_elevation = rules.river_min_elevation;
	params.river_max_elevation = rules.river_max_elevation;
	params.river_channels = rules.river_channels;
	params.poison_moisture = rules.poison_moisture;
	params.poison_chance = rules.poison_chance;
	params.town_chance = rules.town_chance;
	params.town_block = rules.town_block;
	params.town_margin = rules.town_margin;
	params.building_min = rules.building_min;
	params.building_max = rules.building_max;
	params.npcs_min = rules.npcs_min;
	params.npcs_max = rules.npcs_max;
	params.town_shops = rules.town_shops;
	params.town_items_min = rules.town_items_min;
	params.town_items_max = rules.town_items_max;
	params.stair_chance = rules.stair_chance;
	params.secret_chance = rules.secret_chance;
	params.vista_chance = rules.vista_chance;
	params.wander_groups = rules.wander_groups;
	params.rules = &rules;
	return params;
}

struct town_info {
	location sector;
	location site;
	location start_inside;
	std::string name;
	town_style style = town_style::VILLAGE;
	int index = -1;
};

struct stair_pair {
	location surface_sector, surface_loc;
	location cave_sector, cave_loc;
};

int add_out_special(cOutdoors& out, location where, cSpecial node, const std::string& message) {
	if(!message.empty()) {
		node.m1 = short(out.spec_strs.size());
		out.spec_strs.push_back(message);
	}
	int index = int(out.specials.size());
	out.specials.push_back(node);
	out.special_spot[where.x][where.y] = true;
	out.special_locs.push_back(spec_loc_t(where.x, where.y, index));
	return index;
}

bool terrain_walkable(const cScenario& scen, ter_num_t ter) {
	if(size_t(ter) >= scen.ter_types.size()) return false;
	auto b = scen.ter_types[ter].blockage;
	return b == eTerObstruct::CLEAR || b == eTerObstruct::BLOCK_SIGHT || b == eTerObstruct::BLOCK_MONSTERS;
}

/// A stair tile must be walkable, and should look like an entrance rather than
/// a random pit or town marker.
ter_num_t pick_stair_terrain(const cScenario& scen, const terrain_palette& pal, ter_num_t fallback) {
	for(ter_num_t ter : pal.cave_entrance) {
		if(size_t(ter) >= scen.ter_types.size() || !terrain_walkable(scen, ter)) continue;
		std::string n = lower(scen.ter_types[ter].name);
		if(n.find("entrance") != std::string::npos || n.find("hole") != std::string::npos ||
			n.find("stair") != std::string::npos)
			return ter;
	}
	for(ter_num_t ter : pal.cave_entrance)
		if(size_t(ter) < scen.ter_types.size() && terrain_walkable(scen, ter)) return ter;
	for(ter_num_t ter : pal.cavern)
		if(size_t(ter) < scen.ter_types.size() && terrain_walkable(scen, ter)) return ter;
	return fallback;
}

bool out_tile_walkable(const cScenario& scen, const cOutdoors& out, location where) {
	if(where.x < 0 || where.y < 0 || where.x >= int(out.max_dim()) || where.y >= int(out.max_dim()))
		return false;
	return terrain_walkable(scen, out.terrain[where.x][where.y]);
}

bool terrain_is_water(const terrain_palette& pal, ter_num_t ter) {
	for(const auto* list : {&pal.deep_water, &pal.shallow_water, &pal.river})
		for(ter_num_t water : *list)
			if(ter == water) return true;
	return false;
}

/// Nearest walkable tile to `near` in the *cleaned* outdoor map. Used to put a
/// town entrance on the mainland after tiny islands have been removed.
location find_land_site(const cScenario& scen, const cOutdoors& out, location near) {
	auto ok = [&](location at) {
		return out_tile_walkable(scen, out, at);
	};
	if(ok(near)) return near;
	int limit = int(out.max_dim());
	for(int radius = 1; radius < limit; radius++) {
		for(int dy = -radius; dy <= radius; dy++) {
			for(int dx = -radius; dx <= radius; dx++) {
				if(std::max(std::abs(dx), std::abs(dy)) != radius) continue;
				location at = {near.x + dx, near.y + dy};
				if(ok(at)) return at;
			}
		}
	}
	return {-1, -1};
}

/// Remove tiny water pockets and tiny islands from the whole surface. The
/// authored BoE maps are almost entirely one land mass with a few large lakes;
/// pure noise otherwise leaves dozens of one-tile islands that look wrong.
void cleanup_surface(cScenario& scen, const world_params& params, const terrain_palette& pal,
		unsigned extent, unsigned size) {
	unsigned W = extent * size, H = extent * size;
	auto cell = [&](unsigned x, unsigned y) -> ter_num_t& {
		return scen.outdoors[x / size][y / size]->terrain[x % size][y % size];
	};
	auto road = [&](unsigned x, unsigned y) -> bool {
		return scen.outdoors[x / size][y / size]->roads[x % size][y % size];
	};
	std::vector<char> water(W * H);
	for(unsigned y = 0; y < H; y++)
		for(unsigned x = 0; x < W; x++)
			water[y * W + x] = terrain_is_water(pal, cell(x, y));

	struct component {
		std::vector<unsigned> cells;
		bool is_water;
	};
	std::vector<component> comps;
	std::vector<char> seen(W * H, false);
	std::vector<unsigned> queue;
	for(unsigned y = 0; y < H; y++) {
		for(unsigned x = 0; x < W; x++) {
			unsigned start = y * W + x;
			if(seen[start]) continue;
			bool is_water = water[start] != 0;
			queue.clear();
			queue.push_back(start);
			seen[start] = true;
			component comp;
			comp.is_water = is_water;
			for(size_t head = 0; head < queue.size(); head++) {
				unsigned idx = queue[head];
				comp.cells.push_back(idx);
				unsigned cx = idx % W, cy = idx / W;
				const int dxs[4] = {1, -1, 0, 0};
				const int dys[4] = {0, 0, 1, -1};
				for(int d = 0; d < 4; d++) {
					int nx = int(cx) + dxs[d], ny = int(cy) + dys[d];
					if(nx < 0 || ny < 0 || nx >= int(W) || ny >= int(H)) continue;
					unsigned nidx = unsigned(ny) * W + unsigned(nx);
					if(seen[nidx] || (water[nidx] != 0) != is_water) continue;
					seen[nidx] = true;
					queue.push_back(nidx);
				}
			}
			comps.push_back(std::move(comp));
		}
	}

	const unsigned min_water = 6;   // puddles smaller than this become land
	const unsigned min_land = 10;   // islands smaller than this become water
	for(const component& comp : comps) {
		if(comp.is_water && comp.cells.size() >= min_water) continue;
		if(!comp.is_water && comp.cells.size() >= min_land) continue;
		// Never remove a component that carries a road; that would cut the
		// generated road network.
		bool has_road = false;
		for(unsigned idx : comp.cells)
			if(road(idx % W, idx / W)) has_road = true;
		if(has_road) continue;
		// Fill with the most common neighbouring terrain of the opposite kind.
		std::map<ter_num_t, int> counts;
		for(unsigned idx : comp.cells) {
			unsigned cx = idx % W, cy = idx / W;
			const int dxs[4] = {1, -1, 0, 0};
			const int dys[4] = {0, 0, 1, -1};
			for(int d = 0; d < 4; d++) {
				int nx = int(cx) + dxs[d], ny = int(cy) + dys[d];
				if(nx < 0 || ny < 0 || nx >= int(W) || ny >= int(H)) continue;
				ter_num_t other = cell(unsigned(nx), unsigned(ny));
				bool other_water = terrain_is_water(pal, other);
				if(other_water == comp.is_water) continue;
				counts[other]++;
			}
		}
		ter_num_t fill = comp.is_water
			? pick(pal.grass, 0)
			: pick(pal.shallow_water, pick(pal.deep_water, 0));
		int best = 0;
		for(const auto& [ter, count] : counts)
			if(count > best) {
				best = count;
				fill = ter;
			}
		for(unsigned idx : comp.cells) cell(idx % W, idx / W) = fill;
	}
}

/// A readable sign tile next to `where`, if the palette has sign art.
bool place_sign(const world_params& params, cOutdoors& out, location where, const std::string& text) {
	if(params.palette.sign.empty()) return false;
	for(location step : {location{1, 0}, location{-1, 0}, location{0, 1}, location{0, -1}, location{0, 0}}) {
		location at = {where.x + step.x, where.y + step.y};
		if(at.x < 1 || at.y < 1 || at.x >= int(out.max_dim()) - 1 || at.y >= int(out.max_dim()) - 1) continue;
		if(out.roads[at.x][at.y]) continue;
		out.terrain[at.x][at.y] = params.palette.sign.front();
		out.sign_locs.push_back(sign_loc_t(at.x, at.y, text));
		return true;
	}
	return false;
}

/// Put a town-name sign a few tiles out along the road that leads to the town,
/// not right on top of the entrance.
bool place_town_sign(const world_params& params, cOutdoors& out, location town_site, const std::string& text) {
	int dim = int(out.max_dim());
	location best = {-1, -1};
	for(int radius = 4; radius <= 10 && best.x < 0; radius++) {
		for(int dy = -radius; dy <= radius && best.x < 0; dy++) {
			for(int dx = -radius; dx <= radius && best.x < 0; dx++) {
				if(std::max(std::abs(dx), std::abs(dy)) != radius) continue;
				location at = {town_site.x + dx, town_site.y + dy};
				if(at.x < 1 || at.y < 1 || at.x >= dim - 1 || at.y >= dim - 1) continue;
				if(out.roads[at.x][at.y]) best = at;
			}
		}
	}
	if(best.x < 0) {
		for(location step : {location{0, 1}, location{1, 0}, location{0, -1}, location{-1, 0}}) {
			location at = {town_site.x + step.x * 5, town_site.y + step.y * 5};
			if(params.scenario && out_tile_walkable(*params.scenario, out, at)) { best = at; break; }
		}
	}
	if(best.x < 0) return false;
	return place_sign(params, out, best, text);
}

std::string compass(int dx, int dy) {
	if(dx == 0 && dy == 0) return "here";
	if(std::abs(dx) > std::abs(dy) * 2) return dx > 0 ? "east" : "west";
	if(std::abs(dy) > std::abs(dx) * 2) return dy > 0 ? "south" : "north";
	if(dx > 0 && dy > 0) return "south-east";
	if(dx > 0 && dy < 0) return "north-east";
	if(dx < 0 && dy > 0) return "south-west";
	return "north-west";
}

std::string describe_towns(const std::vector<town_info>& towns, location world_pos, unsigned sector_size) {
	std::vector<std::pair<int, size_t>> near;
	for(size_t i = 0; i < towns.size(); i++) {
		location t = {towns[i].sector.x * int(sector_size) + towns[i].site.x, towns[i].sector.y * int(sector_size) + towns[i].site.y};
		near.push_back({std::abs(t.x - world_pos.x) + std::abs(t.y - world_pos.y), i});
	}
	std::stable_sort(near.begin(), near.end());
	std::string text;
	for(size_t i = 0; i < near.size() && i < 2; i++) {
		const town_info& town = towns[near[i].second];
		location t = {town.sector.x * int(sector_size) + town.site.x, town.sector.y * int(sector_size) + town.site.y};
		if(!text.empty()) text += "|";
		text += town.name + " - " + compass(t.x - world_pos.x, t.y - world_pos.y);
	}
	return text;
}

void add_encounters(const world_params& params, cOutdoors& out, cScenario& scen) {
	if(scen.scen_monsters.size() <= 1) return;
	location sector = {out.x, out.y};
	auto make_group = [&](int channel, bool strong) {
		cOutdoors::cWandering group;
		int count = strong ? 3 : 1 + int(sector_roll(params, sector, channel) * 3);
		for(int i = 0; i < count; i++) {
			size_t mon = 1 + size_t(sector_roll(params, sector, channel + 1 + i) *
				double(scen.scen_monsters.size() - 1));
			if(mon >= scen.scen_monsters.size()) mon = scen.scen_monsters.size() - 1;
			group.monst[i] = mon_num_t(mon);
		}
		group.cant_flee = false;
		group.forced = false;
		return group;
	};
	int groups = std::max(1, params.wander_groups);
	for(int i = 0; i < groups; i++)
		out.wandering[i] = make_group(300 + i * 7, false);
	// Some sectors hold a tougher fixed encounter.
	if(sector_roll(params, sector, 350) < 0.22)
		out.special_enc[0] = make_group(360, true);
	// Wandering monsters appear from these tiles.
	for(size_t i = 0; i < out.wandering_locs.size(); i++) {
		location where = {-1, -1};
		for(int attempt = 0; attempt < 64 && where.x < 0; attempt++) {
			location try_loc = {int(sector_roll(params, sector, 370 + int(i) * 8 + attempt) *
				(out.max_dim() - 4)) + 2,
				int(sector_roll(params, sector, 371 + int(i) * 8 + attempt) *
				(out.max_dim() - 4)) + 2};
			if(out_tile_walkable(scen, out, try_loc) && !out.roads[try_loc.x][try_loc.y])
				where = try_loc;
		}
		if(where.x < 0) where = {int(out.max_dim()) / 2, int(out.max_dim()) / 2};
		out.wandering_locs[i] = where;
	}
}

void add_vistas_and_secrets(const world_params& params, cOutdoors& out, cScenario& scen,
		const endless_rules& rules, bool underground) {
	location sector = {out.x, out.y};
	if(sector_roll(params, sector, 5000) < params.vista_chance) {
		location best = {-1, -1};
		double best_height = underground ? 0.0 : -1.0;
		for(unsigned y = 3; y + 3 < out.max_dim(); y += 3) {
			for(unsigned x = 3; x + 3 < out.max_dim(); x += 3) {
				location at = {int(x), int(y)};
				if(!out_tile_walkable(scen, out, at) || out.roads[x][y]) continue;
				if(!out.city_locs.empty() && out.city_locs.front() == at) continue;
				double h = underground ? sector_roll(params, sector, 5100 + int(x * 7 + y * 13))
					: elevation(params, sector.x * int(params.sector_size) + int(x),
						sector.y * int(params.sector_size) + int(y));
				if(h > best_height) {
					best_height = h;
					best = at;
				}
			}
		}
		if(best.x >= 0 && !rules.vista_texts.empty()) {
			cSpecial node;
			node.type = eSpecType::DISPLAY_MSG;
			std::string text = rules.vista_texts[size_t(sector_roll(params, sector, 5200) * rules.vista_texts.size()) % rules.vista_texts.size()];
			add_out_special(out, best, node, text);
		}
	}
	if(sector_roll(params, sector, 5300) < params.secret_chance) {
		location best = {-1, -1};
		double best_score = -1;
		for(unsigned y = 4; y + 4 < out.max_dim(); y += 4) {
			for(unsigned x = 4; x + 4 < out.max_dim(); x += 4) {
				location at = {int(x), int(y)};
				if(!out_tile_walkable(scen, out, at) || out.roads[x][y]) continue;
				// Prefer far from roads and town entrances.
				double score = 0;
				for(int dy = -6; dy <= 6; dy += 2)
					for(int dx = -6; dx <= 6; dx += 2) {
						int nx = int(x) + dx, ny = int(y) + dy;
						if(nx < 0 || ny < 0 || nx >= int(out.max_dim()) || ny >= int(out.max_dim())) continue;
						if(out.roads[nx][ny]) score -= 1;
					}
				for(const spec_loc_t& city : out.city_locs)
					score -= std::abs(city.x - int(x)) + std::abs(city.y - int(y));
				score += sector_roll(params, sector, 5400 + int(x * 3 + y * 5));
				if(score > best_score) {
					best_score = score;
					best = at;
				}
			}
		}
		if(best.x >= 0) {
			if(!scen.scen_items.empty() && sector_roll(params, sector, 5500) < 0.5) {
				cSpecial node;
				node.type = eSpecType::FORCED_GIVE;
				size_t item = 1 + size_t(sector_roll(params, sector, 5600) * double(scen.scen_items.size() - 1));
				if(item >= scen.scen_items.size()) item = scen.scen_items.size() - 1;
				node.ex1a = short(item);
				node.ex1b = -1;
				std::string text = rules.secret_texts.empty() ? "You find something hidden here."
					: rules.secret_texts[size_t(sector_roll(params, sector, 5700) * rules.secret_texts.size()) % rules.secret_texts.size()];
				text += "|You take it with you.";
				add_out_special(out, best, node, text);
			} else {
				cSpecial node;
				node.type = eSpecType::DISPLAY_MSG;
				std::string text = rules.secret_texts.empty() ? "There is something strange here."
					: rules.secret_texts[size_t(sector_roll(params, sector, 5700) * rules.secret_texts.size()) % rules.secret_texts.size()];
				add_out_special(out, best, node, text);
			}
		}
	}
}

/// Carve a road from `from` to the nearest existing road or sector edge. The
/// terrain generator lays roads from the raw hub before the island cleanup and
/// town-site relocation, so the final entrance can end up a few tiles off the
/// network; this guarantees the town is reachable.
void connect_road(cScenario& scen, cOutdoors& out, location from, const terrain_palette& pal) {
	int dim = int(out.max_dim());
	if(from.x < 0 || from.y < 0 || from.x >= dim || from.y >= dim) return;
	std::vector<std::vector<location>> parent(dim, std::vector<location>(dim, {-1, -1}));
	std::vector<std::vector<bool>> seen(dim, std::vector<bool>(dim, false));
	std::vector<location> queue = {from};
	seen[from.x][from.y] = true;
	location target = {-1, -1};
	for(size_t head = 0; head < queue.size() && target.x < 0; head++) {
		location here = queue[head];
		bool edge = here.x == 0 || here.y == 0 || here.x == dim - 1 || here.y == dim - 1;
		if(here.x != from.x || here.y != from.y) {
			if(edge || out.roads[here.x][here.y]) {
				target = here;
				break;
			}
		}
		for(location step : {location{-1, 0}, location{1, 0}, location{0, -1}, location{0, 1}}) {
			int nx = here.x + step.x, ny = here.y + step.y;
			if(nx < 0 || ny < 0 || nx >= dim || ny >= dim) continue;
			if(seen[nx][ny]) continue;
			seen[nx][ny] = true;
			parent[nx][ny] = here;
			queue.push_back({nx, ny});
		}
	}
	if(target.x < 0) return;
	std::vector<location> path;
	for(location at = target; at.x >= 0; at = parent[at.x][at.y]) {
		path.push_back(at);
		if(at.x == from.x && at.y == from.y) break;
	}
	std::reverse(path.begin(), path.end());
	for(location at : path) {
		out.roads[at.x][at.y] = true;
		ter_num_t ter = out.terrain[at.x][at.y];
		if(terrain_is_water(pal, ter)) {
			out.terrain[at.x][at.y] = pick(pal.bridge, pick(pal.shore, pick(pal.grass, 0)));
		} else if(size_t(ter) < scen.ter_types.size()) {
			auto b = scen.ter_types[ter].blockage;
			if(b == eTerObstruct::BLOCK_MOVE_AND_SIGHT || b == eTerObstruct::BLOCK_MOVE_AND_SHOOT)
				out.terrain[at.x][at.y] = pick(pal.grass, pick(pal.ground, ter));
		}
	}
}

/// Pick a walkable tile that is not a road and not the town entrance.
location pick_feature_tile(const world_params& params, cOutdoors& out, cScenario& scen, location sector, int channel) {
	for(int attempt = 0; attempt < 96; attempt++) {
		location at = {int(sector_roll(params, sector, channel + attempt) * (out.max_dim() - 6)) + 3,
			int(sector_roll(params, sector, channel + 100 + attempt) * (out.max_dim() - 6)) + 3};
		if(!out_tile_walkable(scen, out, at)) continue;
		if(out.roads[at.x][at.y]) continue;
		bool city = false;
		for(const spec_loc_t& c : out.city_locs)
			if(c == at) city = true;
		if(city) continue;
		return at;
	}
	return {-1, -1};
}
} // namespace

/// Set the elevation bands from quantiles of this world's height field. The
/// authored maps have large, coherent mountain/hill regions; fixed thresholds
/// drift with the seed, so calibrate to the target proportions once per world.
void calibrate_bands(world_params& params, unsigned extent, unsigned size) {
	const int samples = 96;
	int W = int(extent * size), H = int(extent * size);
	std::vector<double> heights;
	heights.reserve(samples * samples);
	for(int sy = 0; sy < samples; sy++)
		for(int sx = 0; sx < samples; sx++) {
			int x = int(double(sx) / samples * W);
			int y = int(double(sy) / samples * H);
			heights.push_back(elevation(params, x, y));
		}
	std::sort(heights.begin(), heights.end());
	auto q = [&](double f) {
		f = std::clamp(f, 0.0, 1.0);
		size_t idx = size_t(f * double(heights.size() - 1));
		return heights[idx];
	};
	double w = std::clamp(params.water_fraction, 0.01, 0.4);
	double h = std::clamp(params.hill_fraction, 0.01, 0.6);
	double m = std::clamp(params.mountain_fraction, 0.01, 0.7);
	double sum = w + h + m;
	if(sum > 0.9) {
		w *= 0.9 / sum;
		h *= 0.9 / sum;
		m *= 0.9 / sum;
	}
	params.sea_level = q(w * 0.5);
	params.shore_level = q(w);
	params.hill_level = q(1.0 - m - h);
	params.mountain_level = q(1.0 - m);
}

void generate_world(const endless_world& world, cScenario& scen) {
	unsigned extent = world.extent ? world.extent : 8;
	unsigned size = world.sector_size ? world.sector_size : unsigned(AREA_MEDIUM);
	const endless_rules& rules = world.rules ? *world.rules : current_endless_rules();

	// Learn the palette from the template *before* its maps are replaced.
	terrain_palette palette = world.palette;
	if(palette.grass.empty()) palette = palette_from_scenario(scen, rules);
	if(palette.wall_sign.empty()) palette.wall_sign = palette.sign;
	scen.outdoor_size = size;
	// Rebuild the outdoor grid from scratch. vector2d::resize does not preserve
	// a grid of raw pointers correctly when both dimensions change (it leaves
	// duplicates), and cScenario::destroy_terrain deletes every slot — which
	// would double-delete the template's sectors. Delete the old ones explicitly
	// and assign a fresh grid instead.
	for(size_t x = 0; x < scen.outdoors.width(); x++)
		for(size_t y = 0; y < scen.outdoors.height(); y++) {
			delete scen.outdoors[x][y];
			scen.outdoors[x][y] = nullptr;
		}
	scen.outdoors = vector2d<cOutdoors*>(extent * 2, extent);
	for(unsigned x = 0; x < extent * 2; x++) {
		for(unsigned y = 0; y < extent; y++) {
			scen.outdoors[x][y] = new cOutdoors(scen, size);
			scen.outdoors[x][y]->resize(size);
		}
	}

	world_params surface = layer_params(world, world_layer::SURFACE, rules);
	surface.palette = palette;
	surface.scenario = &scen;
	calibrate_bands(surface, extent, size);
	world_params caves = layer_params(world, world_layer::UNDERGROUND, rules);
	caves.palette = palette;
	caves.scenario = &scen;

	// The surface, left half of the grid. Template towns, shops and town mods
	// refer to the template's maps, not the generated ones.
	for(cTown* town : scen.towns) delete town;
	scen.towns.clear();
	scen.shops.clear();
	scen.store_item_rects.clear();
	for(spec_loc_t& mod : scen.town_mods) mod.spec = -1;
	location start = world.start_sector;
	if(start.x < 0 || start.y < 0 || start.x >= int(extent) || start.y >= int(extent)) start = {0, 0};
	std::vector<town_info> towns;
	std::vector<stair_pair> stairs;
	int start_town_index = -1;
	location start_town_room = {-1, -1};

	// First pass: natural terrain and roads for every surface sector.
	for(unsigned y = 0; y < extent; y++) {
		for(unsigned x = 0; x < extent; x++) {
			location sector = {int(x), int(y)};
			cOutdoors& out = *scen.outdoors[x][y];
			out.x = sector.x;
			out.y = sector.y;
			world_params sec_params = surface;
			sec_params.force_town = (sector.x == start.x && sector.y == start.y);
			generate_sector(sec_params, out, sector);
		}
	}

	// Remove tiny islands and puddles across sector boundaries. Authored BoE
	// outdoor maps are almost all one land mass with a few large lakes; noise
	// alone leaves a speckle of one-tile islands.
	cleanup_surface(scen, surface, palette, extent, size);

	auto make_town_at = [&](location sector, location site, bool is_start) -> bool {
		cOutdoors& out = *scen.outdoors[sector.x][sector.y];
		site = find_land_site(scen, out, site);
		if(site.x < 0 && is_start) {
			// The start town must exist; make a small patch of ground.
			site = {int(size) / 2, int(size) / 2};
			for(int dy = -2; dy <= 2; dy++)
				for(int dx = -2; dx <= 2; dx++) {
					int nx = site.x + dx, ny = site.y + dy;
					if(nx < 0 || ny < 0 || nx >= int(out.max_dim()) || ny >= int(out.max_dim())) continue;
					out.terrain[nx][ny] = pick(palette.ground, out.terrain[nx][ny]);
				}
			out.roads[site.x][site.y] = true;
		}
		if(site.x < 0) return false;

		int town_index = int(scen.towns.size());
		scen.towns.push_back(new cTown(scen, world.town_size ? world.town_size : rules.town_size));
		cTown& town = *scen.towns.back();
		location room = {-1, -1};
		std::vector<location> doorways = generate_town(surface, town, sector, &room);
		furnish_town(surface, town, sector, scen, sector.y * int(extent * 2) + sector.x, doorways, &room);
		out.city_locs.push_back(spec_loc_t(site.x, site.y, town_index));

		// A town entrance needs a terrain that opens a town, or a fallback
		// special node. Prefer the terrain; it is what authored scenarios use.
		for(int dy = -1; dy <= 1; dy++)
			for(int dx = -1; dx <= 1; dx++) {
				int nx = site.x + dx, ny = site.y + dy;
				if(nx < 0 || ny < 0 || nx >= int(out.max_dim()) || ny >= int(out.max_dim())) continue;
				out.terrain[nx][ny] = pick(palette.ground, out.terrain[nx][ny]);
			}
		connect_road(scen, out, site, palette);
		out.roads[site.x][site.y] = true;
		ter_num_t marker = pick(palette.town_marker, out.terrain[site.x][site.y]);
		if(size_t(marker) < scen.ter_types.size() && scen.ter_types[marker].special == eTerSpec::TOWN_ENTRANCE) {
			out.terrain[site.x][site.y] = marker;
		} else {
			cSpecial node;
			node.type = eSpecType::OUT_FORCE_TOWN;
			node.ex1a = short(town_index);
			node.ex1b = 0;
			node.ex2a = short(town.start_locs[0].x);
			node.ex2b = short(town.start_locs[0].y);
			add_out_special(out, site, node, "You enter " + town.name + ".");
		}
		place_town_sign(surface, out, site, town.name);

		// Leaving town should put the party right next to the entrance, not one
		// tile off in whatever direction they happened to walk. All four exits
		// point at the same adjacent walkable tile.
		location exit_tile = site;
		for(location step : {location{0, 1}, location{1, 0}, location{0, -1}, location{-1, 0}}) {
			location at = {site.x + step.x, site.y + step.y};
			if(out_tile_walkable(scen, out, at)) {
				exit_tile = at;
				break;
			}
		}
		for(int i = 0; i < 4; i++)
			town.exits[i] = spec_loc_t(exit_tile.x, exit_tile.y, -1);

		town_info info;
		info.sector = sector;
		info.site = site;
		info.start_inside = room;
		info.name = town.name;
		info.style = style_of(surface, sector);
		info.index = town_index;
		towns.push_back(info);
		if(is_start) {
			start_town_index = town_index;
			start_town_room = room;
		}
		return true;
	};

	// Second pass: encounters, vistas/secrets and towns on the cleaned map.
	for(unsigned y = 0; y < extent; y++) {
		for(unsigned x = 0; x < extent; x++) {
			location sector = {int(x), int(y)};
			cOutdoors& out = *scen.outdoors[x][y];
			add_encounters(surface, out, scen);
			add_vistas_and_secrets(surface, out, scen, rules, false);

			bool is_start = (sector.x == start.x && sector.y == start.y);
			if(!has_town(surface, sector) && !is_start) continue;
			location site = town_site(surface, sector);
			if(site.x < 0) site = hub_of(surface, sector);
			if(site.x < 0) continue;
			make_town_at(sector, site, is_start);
		}
	}

	// If the start sector somehow produced no town, force one there.
	if(start_town_index < 0) {
		location site = hub_of(surface, start);
		if(site.x < 0) site = {int(size) / 2, int(size) / 2};
		make_town_at(start, site, true);
	}

	// Road signs: a signpost at junctions names the nearest towns.
	for(unsigned y = 0; y < extent; y++) {
		for(unsigned x = 0; x < extent; x++) {
			location sector = {int(x), int(y)};
			cOutdoors& out = *scen.outdoors[x][y];
			if(sector_roll(surface, sector, 6500) > 0.55) continue;
			location junction = {-1, -1};
			for(unsigned jy = 2; jy + 2 < out.max_dim() && junction.x < 0; jy += 2) {
				for(unsigned jx = 2; jx + 2 < out.max_dim() && junction.x < 0; jx += 2) {
					if(!out.roads[jx][jy]) continue;
					int neighbours = 0;
					if(out.roads[jx + 1][jy]) neighbours++;
					if(out.roads[jx - 1][jy]) neighbours++;
					if(out.roads[jx][jy + 1]) neighbours++;
					if(out.roads[jx][jy - 1]) neighbours++;
					if(neighbours >= 3) junction = {int(jx), int(jy)};
				}
			}
			if(junction.x < 0) continue;
			location world_pos = {sector.x * int(size) + junction.x, sector.y * int(size) + junction.y};
			place_sign(surface, out, junction, describe_towns(towns, world_pos, size));
		}
	}

	// Staircases down. One per some sectors, paired by coordinate with the caves.
	for(unsigned y = 0; y < extent; y++) {
		for(unsigned x = 0; x < extent; x++) {
			location sector = {int(x), int(y)};
			if(sector_roll(surface, sector, 7000) >= surface.stair_chance) continue;
			cOutdoors& out = *scen.outdoors[x][y];
			location where = pick_feature_tile(surface, out, scen, sector, 7100);
			if(where.x < 0) continue;
			location cave_sector = underground_sector(world, sector);
			location cave_loc = {int(size / 2 + (sector_roll(surface, sector, 7200) - 0.5) * size * 0.5),
				int(size / 2 + (sector_roll(surface, sector, 7300) - 0.5) * size * 0.5)};
			cave_loc.x = std::clamp(cave_loc.x, 3, int(size) - 4);
			cave_loc.y = std::clamp(cave_loc.y, 3, int(size) - 4);
			ter_num_t stair_ter = pick_stair_terrain(scen, palette,
				pick(palette.hills, pick(palette.grass, out.terrain[where.x][where.y])));
			out.terrain[where.x][where.y] = stair_ter;
			cSpecial down;
			down.type = eSpecType::OUT_MOVE_PARTY;
			down.ex1a = short(cave_loc.x);
			down.ex1b = short(cave_loc.y);
			down.ex2a = short(cave_sector.x);
			down.ex2b = short(cave_sector.y);
			add_out_special(out, where, down, "You descend into the caves beneath the surface.");
			stairs.push_back({sector, where, cave_sector, cave_loc});
		}
	}

	// The caves, right half of the grid, using the same seed.
	for(unsigned y = 0; y < extent; y++) {
		for(unsigned x = 0; x < extent; x++) {
			location sector = {int(x), int(y)};
			cOutdoors& out = *scen.outdoors[x + extent][y];
			out.x = sector.x + int(extent);
			out.y = sector.y;
			generate_sector(caves, out, underground_sector(world, sector));
			add_encounters(caves, out, scen);
			add_vistas_and_secrets(caves, out, scen, rules, true);
		}
	}

	// Carve the paired staircases and put the way back up.
	for(const stair_pair& pair : stairs) {
		if(pair.cave_sector.x < 0 || pair.cave_sector.x >= int(extent * 2) ||
			pair.cave_sector.y < 0 || pair.cave_sector.y >= int(extent)) continue;
		cOutdoors& cave = *scen.outdoors[pair.cave_sector.x][pair.cave_sector.y];
		ter_num_t floor = pick(palette.cavern, pick(palette.rock, 0));
		for(int dy = -2; dy <= 2; dy++)
			for(int dx = -2; dx <= 2; dx++) {
				int nx = pair.cave_loc.x + dx, ny = pair.cave_loc.y + dy;
				if(nx < 1 || ny < 1 || nx >= int(cave.max_dim()) - 1 || ny >= int(cave.max_dim()) - 1) continue;
				cave.terrain[nx][ny] = floor;
			}
		cave.terrain[pair.cave_loc.x][pair.cave_loc.y] = pick_stair_terrain(scen, palette, floor);
		cSpecial up;
		up.type = eSpecType::OUT_MOVE_PARTY;
		up.ex1a = short(pair.surface_loc.x);
		up.ex1b = short(pair.surface_loc.y);
		up.ex2a = short(pair.surface_sector.x);
		up.ex2b = short(pair.surface_sector.y);
		add_out_special(cave, pair.cave_loc, up, "You climb back up to the surface.");
		place_sign(caves, cave, pair.cave_loc, "Stairs up");
	}

	// The scenario's start must point into the generated world: the template's
	// start town/position do not exist here.
	scen.which_town_start = size_t(start_town_index < 0 ? 0 : start_town_index);
	scen.where_start = start_town_room;
	if(start_town_room.x < 0) scen.where_start = {int(world.town_size ? world.town_size : rules.town_size) / 2,
		int(world.town_size ? world.town_size : rules.town_size) / 2};
	scen.out_sec_start = start;
	location start_site = town_site(surface, start);
	if(start_site.x < 0) start_site = {int(size) / 2, int(size) / 2};
	scen.out_start = start_site;
}

namespace {
world_request& mutable_request() {
	static world_request request;
	return request;
}
} // namespace

void request_world(const world_request& request) {
	mutable_request() = request;
}

const world_request& pending_world() {
	return mutable_request();
}

bool apply_pending_request(cScenario& scen) {
	if(!mutable_request().active) return false;
	// Deliberately *not* one-shot: a command-line scenario is probed once and then
	// loaded for real, and both need the generated world. Generation is a pure
	// function of the seed, so regenerating is harmless.
	scen.endless = mutable_request().world;
	apply_endless(scen);
	return true;
}

void apply_endless(cScenario& scen) {
	if(scen.endless) generate_world(*scen.endless, scen);
}


} // namespace endless
