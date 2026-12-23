//
//  game_def.hpp
//  BoE
//
//  Created as part of the multi-engine refactor.
//
//

#ifndef BOE_GAMEDEF_GAME_DEF_HPP
#define BOE_GAMEDEF_GAME_DEF_HPP

#include <filesystem>
#include <map>
#include <string>
#include <vector>

// Game profiles ("engines") are data-driven. Each game is a directory
// containing a game.json plus any assets it overrides (splash art, startup
// music, etc.). Profiles are discovered by scanning one or more root
// directories; when the same id appears in several roots, the last root
// scanned wins, so a user-installable directory can override built-ins.
namespace fs = std::filesystem;

struct GameDef {
	std::string id;    // Must match the profile's directory name
	std::string title; // Window title / menu heading
	std::string version; // Display version string (e.g. "3.0"); may be empty
	std::string notes;   // Free-form note shown by --list-games (e.g. "stub profile")
	fs::path dir;        // The profile directory itself
	size_t default_party_size = 6; // Party size used when starting a new game
	size_t max_party_size = 6;     // The largest party this game allows
	// Baseline feature flags; scenario-defined flags override these.
	std::map<std::string, std::vector<std::string>> features;
	// Asset slots. Empty means "use the engine default".
	std::string splash;        // Graphics resource name for the startup splash
	std::string startup_music; // Sound resource name played during the splash
};

struct GameScanResult {
	// id -> def, ordered by id. Later roots override earlier ones.
	std::map<std::string, GameDef> games;
	std::vector<std::string> warnings; // Skipped profiles and other non-fatal problems
};

/// Scans each root for immediate subdirectories containing a game.json.
GameScanResult scan_games(const std::vector<fs::path>& roots);

/// Parses a single profile directory; throws std::runtime_error with a
/// helpful message if game.json is missing, malformed, or invalid.
GameDef load_game_def(const fs::path& dir);

/// The engine profile the game is currently running. Before a profile is
/// selected, this returns a default whose behavior matches the classic
/// BoE-only build.
const GameDef& current_game_def();
void set_current_game_def(const GameDef& def);

#endif
