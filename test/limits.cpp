#include <fstream>
#include "catch.hpp"

#include "scenario/outdoors.hpp"
#include "scenario/scenario.hpp"
#include "universe/party.hpp"
#include "universe/pc.hpp"
#include "universe/universe.hpp"
#include "fileio/tagfile.hpp"
#include "tools/xml.hpp"

// Defined in fileio_scen.cpp; also used by scen_read.cpp / scen_write.cpp
using xml::Document;
using xml::Printer;
extern Document xmlDocFromStream(std::istream& stream, std::string name);
extern void readScenarioFromXml(Document&& data, cScenario& scenario);
extern void writeScenarioToXml(Printer&& data, cScenario& scenario);

TEST_CASE("Dynamic party capacity") {
	cParty party(PARTY_BLANK);
	CHECK(party.size() == cParty::DEFAULT_PARTY_SIZE);

	party.resize(8);
	REQUIRE(party.size() == 8);
	party[7].name = "Eighth";
	CHECK(party[7].name == "Eighth");

	party.resize(6);
	CHECK(party.size() == 6);
}

TEST_CASE("Dynamic spellbook capacity") {
	cPlayer pc(no_party);
	CHECK(pc.mage_spells.size() == cPlayer::SPELL_COUNT);
	CHECK(pc.priest_spells.size() == cPlayer::SPELL_COUNT);

	pc.mage_spells.resize(128);
	pc.priest_spells.resize(128);
	pc.mage_spells[127] = true;
	pc.priest_spells[100] = true;
	CHECK(pc.mage_spells[127]);
	CHECK(pc.priest_spells[100]);
	CHECK(pc.mage_spells.any());
	CHECK(pc.priest_spells.any());
}

TEST_CASE("Dynamic outdoor sector size") {
	cScenario scen;
	cOutdoors out(scen, AREA_HUGE);
	CHECK(out.max_dim() == AREA_HUGE);
	CHECK(out.terrain.width() == AREA_HUGE);
	CHECK(out.special_spot.size() == AREA_HUGE);
	CHECK(out.roads.size() == AREA_HUGE);

	out.terrain[AREA_HUGE - 1][AREA_HUGE - 2] = 42;
	out.special_spot[AREA_HUGE - 3][AREA_HUGE - 4] = true;
	out.roads[AREA_HUGE - 5][AREA_HUGE - 6] = true;
	CHECK(out.terrain[AREA_HUGE - 1][AREA_HUGE - 2] == 42);
	CHECK(out.special_spot[AREA_HUGE - 3][AREA_HUGE - 4]);
	CHECK(out.roads[AREA_HUGE - 5][AREA_HUGE - 6]);

	out.resize(AREA_LARGE);
	CHECK(out.max_dim() == AREA_LARGE);
	CHECK(out.terrain.width() == AREA_LARGE);
	CHECK(out.special_spot.size() == AREA_LARGE);
	CHECK(out.special_spot[0].size() == AREA_LARGE);
}

TEST_CASE("Dynamic outdoor cache size") {
	cUniverse univ;
	univ.out.resize(AREA_HUGE);
	CHECK(univ.out.half_dim() == AREA_HUGE);
	CHECK(univ.out.max_dim() == AREA_HUGE * 2);
	CHECK(univ.out.out.width() == AREA_HUGE * 2);
	CHECK(univ.out.out_e.width() == AREA_HUGE * 2);

	univ.out[AREA_HUGE * 2 - 1][AREA_HUGE * 2 - 2] = 7;
	CHECK(univ.out[AREA_HUGE * 2 - 1][AREA_HUGE * 2 - 2] == 7);

	univ.out.resize(AREA_MEDIUM);
	CHECK(univ.out.half_dim() == AREA_MEDIUM);
	CHECK(univ.out.max_dim() == AREA_MEDIUM * 2);
}

#include <fstream>
#include "fileio/tagfile.hpp"

TEST_CASE("Party save/load round-trip with more than six PCs") {
	// Build a party with eight members and give them distinguishable data
	cParty party(PARTY_BLANK);
	party.resize(8);
	REQUIRE(party.size() == 8);
	for(size_t i = 0; i < party.size(); i++) {
		party[i].name = "Tester " + std::to_string(i + 1);
		party[i].cur_health = 10 + i;
		party[i].max_health = 20 + i;
		party[i].level = 1 + i;
	}

	// Write each PC to its own tag file, as the save code does
	std::vector<cTagFile> files(party.size());
	for(size_t i = 0; i < party.size(); i++)
		party[i].writeTo(files[i]);

	// Read back into a fresh six-PC party, which should resize to eight
	cParty loaded(PARTY_BLANK);
	REQUIRE(loaded.size() == 6);
	for(size_t i = 0; i < files.size(); i++) {
		loaded.resize(i + 1);
		loaded[i].readFrom(files[i]);
	}
	REQUIRE(loaded.size() == 8);
	for(size_t i = 0; i < loaded.size(); i++) {
		CHECK(loaded[i].name == "Tester " + std::to_string(i + 1));
		CHECK(loaded[i].cur_health == 10 + i);
		CHECK(loaded[i].max_health == 20 + i);
		CHECK(loaded[i].level == 1 + i);
	}
}

TEST_CASE("Spellbook save/load round-trip with more than 62 spells") {
	cPlayer pc(no_party);
	pc.mage_spells.resize(100);
	pc.priest_spells.resize(100);
	pc.mage_spells[80] = true;
	pc.mage_spells[99] = true;
	pc.priest_spells[75] = true;

	cTagFile file;
	pc.writeTo(file);

	cPlayer loaded(no_party);
	loaded.readFrom(file);
	// The bitset is sized to fit the highest written bit
	CHECK(loaded.mage_spells.size() >= 100);
	CHECK(loaded.priest_spells.size() >= 76);
	CHECK(loaded.mage_spells[80]);
	CHECK(loaded.mage_spells[99]);
	CHECK_FALSE(loaded.mage_spells[81]);
	CHECK(loaded.priest_spells[75]);
	CHECK_FALSE(loaded.priest_spells[76]);
}

TEST_CASE("Outdoor sector size round-trip through scenario XML") {
	// The existing out_size.xml fixture sets <out-size>96</out-size>
	std::ifstream fin;
	fin.exceptions(std::ios_base::badbit);
	fin.open("files/scenario/out_size.xml");
	Document doc = xmlDocFromStream(fin, "out_size.xml");
	cScenario scen;
	REQUIRE_NOTHROW(readScenarioFromXml(std::move(doc), scen));
	REQUIRE(scen.outdoor_size == 96);

	// Build a sector at that size, modify it, and check the sector survives
	// being re-created at the scenario's size
	cOutdoors out(scen, scen.outdoor_size);
	out.terrain[90][91] = 77;
	out.roads[92][93] = true;
	CHECK(out.max_dim() == 96);
	CHECK(out.terrain[90][91] == 77);
	CHECK(out.roads[92][93]);

	// Round-trip the scenario through XML and confirm the size is preserved
	{
		std::ofstream fout;
		fout.exceptions(std::ios_base::badbit);
		fout.open("junk/out_size_rt.xml");
		writeScenarioToXml(Printer("out_size_rt", fout), scen);
	}
	cScenario rescen;
	std::ifstream fin2;
	fin2.exceptions(std::ios::badbit);
	fin2.open("junk/out_size_rt.xml");
	REQUIRE_NOTHROW(readScenarioFromXml(xmlDocFromStream(fin2, "out_size_rt.xml"), rescen));
	CHECK(rescen.outdoor_size == 96);
}
