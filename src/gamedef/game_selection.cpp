//
//  game_selection.cpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#include "gamedef/game_selection.hpp"

namespace {

bool exists(const std::map<std::string, GameDef>& games, const std::string& id) {
	return games.find(id) != games.end();
}

} // namespace

GameResolution resolve_game(
	const std::optional<std::string>& cli_game,
	const std::optional<std::string>& config_default,
	const std::map<std::string, GameDef>& games
) {
	GameResolution result;
	result.ok = true;

	// 1. --game picker: force the GUI picker.
	if(cli_game && *cli_game == "picker") {
		result.selection.source = GameSelection::Source::CLI;
		return result;
	}

	// 2. --game <id>: hard error if unknown.
	if(cli_game) {
		if(exists(games, *cli_game)) {
			result.selection.id = *cli_game;
			result.selection.source = GameSelection::Source::CLI;
			return result;
		}
		result.ok = false;
		result.error = "Unknown game id '" + *cli_game + "'. Use --list-games to see available games.";
		return result;
	}

	// 3. config.json default: soft-fail to the fallback if unknown.
	if(config_default) {
		if(exists(games, *config_default)) {
			result.selection.id = *config_default;
			result.selection.source = GameSelection::Source::CONFIG;
			return result;
		}
		result.warning = "Engine config names default game '" + *config_default + "', which is not installed.";
	}

	// 4. Nothing chosen: let the caller show the picker.
	return result;
}
