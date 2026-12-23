//
//  game_def.cpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#include "gamedef/game_def.hpp"

#include "endless/worldgen.hpp"

#include "gamedef/ruleset.hpp"

#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>
#include <stdexcept>

using json = nlohmann::json;

namespace {

// Reads a string field, throwing a descriptive error if absent or not a string.
std::string require_string(const json& data, const char* key, const fs::path& file) {
	auto iter = data.find(key);
	if(iter == data.end() || iter->is_null())
		throw std::runtime_error("Game profile " + file.string() + ": missing required field \"" + key + "\"");
	if(!iter->is_string())
		throw std::runtime_error("Game profile " + file.string() + ": field \"" + key + "\" must be a string");
	return iter->get<std::string>();
}

// Reads an optional string field.
std::optional<std::string> optional_string(const json& data, const char* key, const fs::path& file) {
	auto iter = data.find(key);
	if(iter == data.end() || iter->is_null()) return std::nullopt;
	if(!iter->is_string())
		throw std::runtime_error("Game profile " + file.string() + ": field \"" + key + "\" must be a string");
	return iter->get<std::string>();
}

// Reads an unsigned integer field, if present.
std::optional<size_t> optional_uint(const json& data, const char* key, const fs::path& file) {
	auto iter = data.find(key);
	if(iter == data.end() || iter->is_null()) return std::nullopt;
	if(!iter->is_number_unsigned() && !iter->is_number_integer())
		throw std::runtime_error("Game profile " + file.string() + ": field \"" + key + "\" must be a non-negative integer");
	if(iter->is_number_integer() && iter->get<long long>() < 0)
		throw std::runtime_error("Game profile " + file.string() + ": field \"" + key + "\" must be a non-negative integer");
	return iter->get<size_t>();
}

} // namespace

GameDef load_game_def(const fs::path& dir) {
	fs::path file = dir / "game.json";
	if(!fs::exists(file))
		throw std::runtime_error("Game profile directory " + dir.string() + " has no game.json");

	json data;
	{
		std::ifstream in(file);
		if(!in)
			throw std::runtime_error("Could not open game profile " + file.string());
		try {
			in >> data;
		} catch(const json::exception& e) {
			throw std::runtime_error("Game profile " + file.string() + " is not valid JSON: " + e.what());
		}
	}
	if(!data.is_object())
		throw std::runtime_error("Game profile " + file.string() + ": top-level value must be an object");

	GameDef def;
	def.dir = dir;
	def.id = require_string(data, "id", file);
	def.title = require_string(data, "title", file);
	def.version = optional_string(data, "version", file).value_or("");
	def.notes = optional_string(data, "notes", file).value_or("");

	auto party = optional_uint(data, "default_party_size", file);
	if(party && *party >= 1) def.default_party_size = *party;
	auto max_party = optional_uint(data, "max_party_size", file);
	if(max_party && *max_party >= 1) def.max_party_size = *max_party;
	if(def.max_party_size < def.default_party_size)
		throw std::runtime_error("Game profile " + file.string() + ": max_party_size must be >= default_party_size");

	if(auto features = data.find("features"); features != data.end() && !features->is_null()) {
		if(!features->is_object())
			throw std::runtime_error("Game profile " + file.string() + ": \"features\" must be an object");
		for(auto& [key, val] : features->items()) {
			std::vector<std::string> versions;
			if(val.is_string()) {
				versions.push_back(val.get<std::string>());
			} else if(val.is_array()) {
				for(const auto& v : val) {
					if(!v.is_string())
						throw std::runtime_error("Game profile " + file.string() + ": feature \"" + key + "\" must map to a string or array of strings");
					versions.push_back(v.get<std::string>());
				}
			} else {
				throw std::runtime_error("Game profile " + file.string() + ": feature \"" + key + "\" must map to a string or array of strings");
			}
			def.features[key] = versions;
		}
	}

	if(auto assets = data.find("assets"); assets != data.end() && !assets->is_null()) {
		if(!assets->is_object())
			throw std::runtime_error("Game profile " + file.string() + ": \"assets\" must be an object");
		def.splash = optional_string(*assets, "splash", file).value_or("");
		def.startup_music = optional_string(*assets, "startup_music", file).value_or("");
	}

	if(def.id != dir.filename().string())
		throw std::runtime_error("Game profile " + file.string() + ": id \"" + def.id + "\" does not match its directory name \"" + dir.filename().string() + "\"");

	return def;
}

GameScanResult scan_games(const std::vector<fs::path>& roots) {
	GameScanResult result;
	for(const auto& root : roots) {
		if(!fs::exists(root)) continue;
		for(const auto& entry : fs::directory_iterator(root)) {
			if(!entry.is_directory()) continue;
			try {
				GameDef def = load_game_def(entry.path());
				result.games[def.id] = def; // Later roots override earlier ones
			} catch(const std::exception& e) {
				result.warnings.push_back(e.what());
			}
		}
	}
	return result;
}

static GameDef& mutable_current_game() {
	static GameDef def = [] {
		GameDef d;
		d.id = "boe";
		d.title = "Blades of Exile";
		return d;
	}();
	return def;
}

const GameDef& current_game_def() {
	return mutable_current_game();
}

void set_current_game_def(const GameDef& def) {
	mutable_current_game() = def;
	// Load the ruleset once, when the profile is chosen, instead of resolving
	// anything per lookup. The game's own ruleset.xml overrides the BoE base;
	// a profile without one simply inherits BoE.
	set_game_ruleset(load_ruleset_for_game(def.dir));
	// Endless mode is game-specific too: the same generator, different terrain
	// bands, town style, feature densities and names. Start from the built-in
	// defaults so switching profiles does not inherit the previous game's rules.
	endless::endless_rules rules = endless::default_endless_rules();
	fs::path endless_file = def.dir / "endless.xml";
	if(fs::exists(endless_file)) {
		std::string err;
		if(!endless::load_endless_rules(endless_file, rules, err))
			std::cerr << "Warning: " << err << std::endl;
	}
	endless::set_endless_rules(rules);
}
