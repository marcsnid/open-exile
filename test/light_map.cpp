#include "catch.hpp"
#include "game/light_map.hpp"

TEST_CASE("Light map RGBA buffer") {
	const std::vector<uint8_t> lit = {0, 1, 2, 0};

	SECTION("buffer size") {
		const auto rgba = make_light_map_rgba(lit, 2, 2);
		CHECK(rgba.size() == 2 * 2 * 4);
	}

	SECTION("RGB is zero") {
		const auto rgba = make_light_map_rgba(lit, 2, 2);
		REQUIRE(rgba.size() == 2 * 2 * 4);
		for(std::size_t cell = 0; cell < lit.size(); ++cell) {
			CHECK(rgba[cell * 4] == 0);
			CHECK(rgba[cell * 4 + 1] == 0);
			CHECK(rgba[cell * 4 + 2] == 0);
		}
	}

	SECTION("lit cells have half-dark alpha") {
		const auto rgba = make_light_map_rgba(lit, 2, 2);
		REQUIRE(rgba.size() == 2 * 2 * 4);
		CHECK(rgba[1 * 4 + 3] == 128);
		CHECK(rgba[2 * 4 + 3] == 128);
	}

	SECTION("unlit cells are opaque") {
		const auto rgba = make_light_map_rgba(lit, 2, 2);
		REQUIRE(rgba.size() == 2 * 2 * 4);
		CHECK(rgba[0 * 4 + 3] == 255);
		CHECK(rgba[3 * 4 + 3] == 255);
	}

	SECTION("custom alpha values") {
		const auto rgba = make_light_map_rgba(lit, 2, 2, 64, 192);
		REQUIRE(rgba.size() == 2 * 2 * 4);
		CHECK(rgba[0 * 4 + 3] == 192);
		CHECK(rgba[1 * 4 + 3] == 64);
		CHECK(rgba[2 * 4 + 3] == 64);
		CHECK(rgba[3 * 4 + 3] == 192);
	}
}
