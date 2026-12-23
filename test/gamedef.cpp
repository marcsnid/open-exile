//
//  gamedef.cpp
//  BoE
//
//  Tests for the data-driven game profile (multi-engine) system.
//
//

#include <filesystem>
#include <fstream>
#include "catch.hpp"
#include "gamedef/game_def.hpp"
#include "gamedef/game_config.hpp"
#include "gamedef/game_selection.hpp"

namespace fs = std::filesystem;

static fs::path game_dir(const std::string& name) {
	return fs::current_path() / "files" / "games" / name;
}

TEST_CASE("Parsing a well-formed game profile") {
	GameDef def = load_game_def(game_dir("good"));
	CHECK(def.id == "good");
	CHECK(def.title == "Good Game");
	CHECK(def.version == "1.2");
	CHECK(def.notes == "A well-formed test profile");
	CHECK(def.default_party_size == 4);
	CHECK(def.max_party_size == 10);
	REQUIRE(def.features.count("some-flag") == 1);
	CHECK(def.features.at("some-flag") == std::vector<std::string>{"V1"});
	REQUIRE(def.features.count("multi-version") == 1);
	CHECK(def.features.at("multi-version") == std::vector<std::string>{"V1", "V2"});
	CHECK(def.splash == "mysplash");
	CHECK(def.startup_music == "SNDMUSIC");
	CHECK(def.dir == game_dir("good"));
}

TEST_CASE("Malformed game profiles are rejected") {
	SECTION("Invalid JSON") {
		REQUIRE_THROWS_AS(load_game_def(game_dir("bad-json")), std::runtime_error);
	}
	SECTION("Missing title") {
		REQUIRE_THROWS_AS(load_game_def(game_dir("missing-title")), std::runtime_error);
	}
	SECTION("Id does not match directory name") {
		REQUIRE_THROWS_AS(load_game_def(game_dir("id-mismatch")), std::runtime_error);
	}
	SECTION("max_party_size below default_party_size") {
		REQUIRE_THROWS_AS(load_game_def(game_dir("party-order")), std::runtime_error);
	}
}

TEST_CASE("Scanning game roots") {
	// files/games contains one good profile and several broken ones; the
	// broken ones produce warnings, the good one is loaded.
	auto result = scan_games({game_dir("")});
	REQUIRE(result.games.size() == 1);
	REQUIRE(result.games.count("good") == 1);
	// One warning per broken profile (including root2-good, whose id
	// doesn't match its directory name)
	CHECK(result.warnings.size() == 5);

	// A profile root that contains no subdirectories yields nothing.
	auto empty_root = scan_games({fs::current_path() / "files" / "games" / "root2-good"});
	CHECK(empty_root.games.empty());
	
	// Verify override semantics directly: a temp root containing a profile
	// with the same id but a different title wins over the earlier root.
	fs::path temp_root = fs::temp_directory_path() / "boe_gamedef_test";
	fs::create_directories(temp_root / "good");
	{
		std::ofstream out(temp_root / "good" / "game.json");
		out << R"({"id": "good", "title": "Shadowed Title"})";
	}
	auto overridden = scan_games({game_dir(""), temp_root});
	REQUIRE(overridden.games.size() == 1);
	CHECK(overridden.games.at("good").title == "Shadowed Title");
	fs::remove_all(temp_root);
}

TEST_CASE("Engine selection precedence") {
	std::map<std::string, GameDef> games;
	GameDef boe; boe.id = "boe"; boe.title = "Blades of Exile";
	GameDef exile3; exile3.id = "exile3"; exile3.title = "Exile III";
	games["boe"] = boe;
	games["exile3"] = exile3;

	SECTION("CLI wins over config") {
		auto r = resolve_game(std::string("exile3"), std::string("boe"), games);
		REQUIRE(r.ok);
		REQUIRE(r.selection.id == std::string("exile3"));
		CHECK(r.selection.source == GameSelection::Source::CLI);
	}
	SECTION("Unknown CLI id is a hard error") {
		auto r = resolve_game(std::string("nope"), std::nullopt, games);
		CHECK_FALSE(r.ok);
		CHECK(r.selection.id == std::nullopt);
	}
	SECTION("--game picker forces the picker") {
		auto r = resolve_game(std::string("picker"), std::string("boe"), games);
		REQUIRE(r.ok);
		CHECK(r.selection.id == std::nullopt);
		CHECK(r.selection.source == GameSelection::Source::CLI);
	}
	SECTION("Config default applies when no CLI") {
		auto r = resolve_game(std::nullopt, std::string("exile3"), games);
		REQUIRE(r.ok);
		REQUIRE(r.selection.id == std::string("exile3"));
		CHECK(r.selection.source == GameSelection::Source::CONFIG);
	}
	SECTION("Unknown config default soft-fails to the picker") {
		auto r = resolve_game(std::nullopt, std::string("nope"), games);
		REQUIRE(r.ok);
		CHECK(r.selection.id == std::nullopt);
		CHECK_FALSE(r.warning.empty());
	}
	SECTION("Nothing selected means show the picker") {
		auto r = resolve_game(std::nullopt, std::nullopt, games);
		REQUIRE(r.ok);
		CHECK(r.selection.id == std::nullopt);
		CHECK(r.selection.source == GameSelection::Source::NONE);
	}
}

TEST_CASE("Engine config file round-trip") {
	fs::path temp = fs::temp_directory_path() / "boe_gamedef_config_test.json";
	fs::remove(temp);

	// Missing file: defaults, no warnings
	GameConfig loaded = load_game_config(temp);
	CHECK_FALSE(loaded.default_game.has_value());
	CHECK(loaded.warnings.empty());

	// Save and load back
	GameConfig config;
	config.default_game = "exile1";
	save_game_config(temp, config);
	loaded = load_game_config(temp);
	REQUIRE(loaded.default_game.has_value());
	CHECK(*loaded.default_game == "exile1");
	CHECK(loaded.warnings.empty());

	// Malformed file: defaults plus a warning
	{
		std::ofstream out(temp);
		out << "not json at all";
	}
	loaded = load_game_config(temp);
	CHECK_FALSE(loaded.default_game.has_value());
	REQUIRE_FALSE(loaded.warnings.empty());

	fs::remove(temp);
}

TEST_CASE("Default engine profile before selection") {
	// The built-in default matches classic BoE behavior
	CHECK(current_game_def().id == "boe");
	CHECK(current_game_def().title == "Blades of Exile");
	CHECK(current_game_def().default_party_size == 6);
}
