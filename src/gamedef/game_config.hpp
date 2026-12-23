//
//  game_config.hpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#ifndef BOE_GAMEDEF_GAME_CONFIG_HPP
#define BOE_GAMEDEF_GAME_CONFIG_HPP

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// The user-facing engine configuration, stored as JSON (config.json in the
// support directory). Deliberately distinct from the legacy prefs system so
// that engine selection works identically on every platform.
struct GameConfig {
	std::optional<std::string> default_game; // Engine to load when --game is not given
	std::vector<std::string> warnings;       // Populated when loading had problems
};

/// Loads config.json; a missing file yields defaults, a malformed file yields
/// defaults plus a warning (a broken config must not brick the engine).
GameConfig load_game_config(const std::filesystem::path& file);

/// Saves config.json (pretty-printed).
void save_game_config(const std::filesystem::path& file, const GameConfig& config);

#endif
