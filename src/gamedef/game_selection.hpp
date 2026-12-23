//
//  game_selection.hpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#ifndef BOE_GAMEDEF_GAME_SELECTION_HPP
#define BOE_GAMEDEF_GAME_SELECTION_HPP

#include "gamedef/game_def.hpp"

#include <map>
#include <optional>
#include <string>

// Resolves which engine profile should run, given the --game command-line
// option, the config.json default, and the set of available profiles.
//
// Precedence:
//   1. --game <id>       (an unknown id is a hard error)
//   2. --game picker     (forces the GUI picker regardless of config)
//   3. config default    (an unknown id there is a soft error: fall back)
//   4. nothing           (selection.id is unset: the caller should show the
//                         picker, falling back to "boe" if no UI is possible)

struct GameSelection {
	// Unset means "no engine resolved; show the picker".
	std::optional<std::string> id;
	enum class Source { NONE, CLI, CONFIG, FALLBACK } source = Source::NONE;
};

struct GameResolution {
	bool ok = false;        // false means the CLI named an unknown game: abort
	std::string error;      // Hard error message when !ok
	std::string warning;    // Soft problem message (e.g. bad config default)
	GameSelection selection;
};

GameResolution resolve_game(
	const std::optional<std::string>& cli_game,
	const std::optional<std::string>& config_default,
	const std::map<std::string, GameDef>& games
);

#endif
