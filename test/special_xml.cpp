#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "catch.hpp"
#include "dialogxml/dialogs/dialog.hpp"
#include "fileio/resmgr/res_strings.hpp"
#include "fileio/special_parse.hpp"
#include "scenario/outdoors.hpp"
#include "scenario/scenario.hpp"
#include "scenario/town.hpp"
#include "tools/xml.hpp"

using namespace std;
using namespace xml;

extern Document xmlDocFromStream(istream& stream, string name);
extern void readScenarioFromXml(Document&& data, cScenario& scenario);
extern void readOutdoorsFromXml(Document&& data, cOutdoors& out);
extern void readTownFromXml(Document&& data, cTown*& town, cScenario& scen);

static Document parseSpecialXml(const string& contents) {
	istringstream input(contents);
	return xmlDocFromStream(input, "specials.xml");
}

static string scenarioWithSpecials(const string& path, const string& root) {
	ifstream input(path);
	string contents((istreambuf_iterator<char>(input)), istreambuf_iterator<char>());
	string closing = "</" + root + ">";
	size_t pos = contents.rfind(closing);
	if(pos == string::npos) throw runtime_error("Missing closing tag in " + path);
	contents.insert(pos, "<specials><node id=\"1\" type=\"disp-msg\" msg=\"9,10,-1\" /></specials>");
	return contents;
}

TEST_CASE("Loading special nodes from XML") {
	ResMgr::strings.pushPath("../rsrc/strings");

	SECTION("Attributes map to special fields and omitted attributes use defaults") {
		Document doc = parseSpecialXml(R"(<specials>
			<node id="1" type="disp-msg" sdf="315, 38" pic="0,4" msg="-1,-1,-1" ex1="-1,-2,-3" ex2="4,5,6" goto="107" />
			<node type="nop" />
			<node id="4" msg="7" />
		</specials>)");
		auto nodes = SpecialParser().parseXml(*doc.FirstChildElement());
		REQUIRE(nodes.size() == 3);
		REQUIRE(nodes.count(1) == 1);
		const cSpecial& full = nodes[1];
		CHECK(full.type == eSpecType::DISPLAY_MSG);
		CHECK(full.sd1 == 315);
		CHECK(full.sd2 == 38);
		CHECK(full.pic == 0);
		CHECK(full.pictype == 4);
		CHECK(full.m1 == -1);
		CHECK(full.m2 == -1);
		CHECK(full.m3 == -1);
		CHECK(full.ex1a == -1);
		CHECK(full.ex1b == -2);
		CHECK(full.ex1c == -3);
		CHECK(full.ex2a == 4);
		CHECK(full.ex2b == 5);
		CHECK(full.ex2c == 6);
		CHECK(full.jumpto == 107);
		cSpecial expected;
		CHECK(nodes[2] == expected);
		CHECK(nodes[4].m1 == 7);
		CHECK(nodes[4].m2 == -1);
		CHECK(nodes[4].pictype == 4);
		CHECK(nodes[4].type == eSpecType::NONE);
	}

	SECTION("Unknown opcodes and invalid numbers are XML parse errors") {
		Document badOpcode = parseSpecialXml(R"(<specials><node type="not-an-opcode" /></specials>)");
		CHECK_THROWS_AS(SpecialParser().parseXml(*badOpcode.FirstChildElement()), xBadVal);
		Document badNumber = parseSpecialXml(R"(<specials><node msg="1,nope,-1" /></specials>)");
		CHECK_THROWS_AS(SpecialParser().parseXml(*badNumber.FirstChildElement()), xBadVal);
		Document tooMany = parseSpecialXml(R"(<specials><node goto="1,2" /></specials>)");
		CHECK_THROWS_AS(SpecialParser().parseXml(*tooMany.FirstChildElement()), xBadVal);
	}

	SECTION("Unknown attributes and child elements are rejected") {
		Document badAttr = parseSpecialXml(R"(<specials><node unknown="1" /></specials>)");
		CHECK_THROWS_AS(SpecialParser().parseXml(*badAttr.FirstChildElement()), xBadAttr);
		Document child = parseSpecialXml(R"(<specials><node><msg>1,2,3</msg></node></specials>)");
		CHECK_THROWS_AS(SpecialParser().parseXml(*child.FirstChildElement()), xBadNode);
	}

	SECTION("Scenario XML contains scenario specials") {
		Document doc = parseSpecialXml(scenarioWithSpecials("files/scenario/minimal.xml", "scenario"));
		cScenario scen;
		readScenarioFromXml(std::move(doc), scen);
		REQUIRE(scen.scen_specials.size() == 2);
		CHECK(scen.scen_specials[1].type == eSpecType::DISPLAY_MSG);
		CHECK(scen.scen_specials[1].m1 == 9);
		CHECK(scen.scen_specials[1].m2 == 10);
	}

	SECTION("Outdoor XML contains outdoor specials") {
		Document doc = parseSpecialXml(scenarioWithSpecials("files/outdoor/minimal.xml", "sector"));
		cScenario scen;
		cOutdoors out(scen);
		readOutdoorsFromXml(std::move(doc), out);
		REQUIRE(out.specials.size() == 2);
		CHECK(out.specials[1].type == eSpecType::DISPLAY_MSG);
		CHECK(out.specials[1].m2 == 10);
	}

	SECTION("Town XML contains town specials") {
		Document doc = parseSpecialXml(scenarioWithSpecials("files/town/minimal.xml", "town"));
		cScenario scen;
		cTown* town = nullptr;
		readTownFromXml(std::move(doc), town, scen);
		REQUIRE(town != nullptr);
		REQUIRE(town->specials.size() == 2);
		CHECK(town->specials[1].type == eSpecType::DISPLAY_MSG);
		CHECK(town->specials[1].m1 == 9);
		delete town;
	}

	ResMgr::strings.popPath();
}
