//
//  game_config.cpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#include "gamedef/game_config.hpp"

#include <nlohmann/json.hpp>
#include <fstream>

using json = nlohmann::json;

GameConfig load_game_config(const fs::path& file) {
	GameConfig config;
	if(!fs::exists(file)) return config;

	json data;
	{
		std::ifstream in(file);
		if(!in) {
			config.warnings.push_back("Could not open engine config " + file.string() + "; using defaults.");
			return config;
		}
		try {
			in >> data;
		} catch(const json::exception& e) {
			config.warnings.push_back("Engine config " + file.string() + " is not valid JSON: " + e.what());
			return config;
		}
	}
	if(!data.is_object()) {
		config.warnings.push_back("Engine config " + file.string() + " must be a JSON object; using defaults.");
		return config;
	}
	if(auto it = data.find("default_game"); it != data.end() && !it->is_null()) {
		if(it->is_string()) {
			config.default_game = it->get<std::string>();
		} else {
			config.warnings.push_back("Engine config " + file.string() + ": \"default_game\" must be a string; ignoring it.");
		}
	}
	return config;
}

void save_game_config(const fs::path& file, const GameConfig& config) {
	json data;
	if(config.default_game) data["default_game"] = *config.default_game;
	data["version"] = 1;
	std::ofstream out(file);
	if(!out) return;
	out << data.dump(1, '\t') << std::endl;
}
