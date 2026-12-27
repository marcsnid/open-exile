//
//  specials_parse.cpp
//  BoE
//
//  Created by Celtic Minstrel on 14-12-02.
//

#include "special_parse.hpp"

#include <cctype>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "dialogxml/dialogs/dialog.hpp"
#include "tools/xml.hpp"

namespace {

void warn_missing_opcode(unsigned short i) {
	static std::set<unsigned short> warned;
	if(!warned.count(i))
		std::cout << "Warning: Missing opcode definition for special node type with ID " << i << std::endl;
	warned.insert(i);
}

const std::map<std::string, eSpecType>& opcode_map() {
	static const std::map<std::string, eSpecType> map = [] {
		std::map<std::string, eSpecType> result;
		result.emplace("nop", eSpecType::NONE);
		using underlying = unsigned short;
		for(underlying i = 1; i < std::numeric_limits<underlying>::max(); i++) {
			eSpecType check = static_cast<eSpecType>(i);
			eSpecCat category = (*check).cat;
			if(category == eSpecCat::INVALID) continue;
			std::string opcode = (*check).opcode();
			if(opcode.empty())
				warn_missing_opcode(i);
			else
				result.emplace(opcode, check);
		}
		return result;
	}();
	return map;
}

bool is_symbol_char(char c) {
	return std::isalnum(static_cast<unsigned char>(c)) || c == '$' || c == '_' || c == '-';
}

bool is_value_char(char c) {
	return std::isdigit(static_cast<unsigned char>(c)) || c == '+' || c == '-';
}

void skip_ws(const std::string& line, size_t& pos) {
	while(pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) pos++;
}

std::string read_symbol(const std::string& line, size_t& pos) {
	size_t start = pos;
	while(pos < line.size() && is_symbol_char(line[pos])) pos++;
	return line.substr(start, pos - start);
}

int read_int(const std::string& line, size_t& pos) {
	skip_ws(line, pos);
	size_t start = pos;
	if(pos < line.size() && (line[pos] == '+' || line[pos] == '-')) pos++;
	size_t digits = pos;
	while(pos < line.size() && std::isdigit(static_cast<unsigned char>(line[pos]))) pos++;
	if(pos == digits) {
		pos = start;
		throw std::pair<eParseError, size_t>{expect_int, start};
	}
	try {
		return std::stoi(line.substr(start, pos - start));
	} catch(const std::out_of_range&) {
		throw std::pair<eParseError, size_t>{expect_int, start};
	}
}

void init_special(cSpecial& spec, eSpecType type) {
	spec.type = type;
	spec.sd1 = -1;
	spec.sd2 = -1;
	spec.m1 = -1;
	spec.m2 = -1;
	spec.m3 = -1;
	spec.pic = -1;
	spec.pictype = 4; // PIC_DLOG
	spec.ex1a = -1;
	spec.ex1b = -1;
	spec.ex1c = -1;
	spec.ex2a = -1;
	spec.ex2b = -1;
	spec.ex2c = -1;
	spec.jumpto = -1;
}

int field_index_for_code(const std::string& code, eParseError& error) {
	if(code == "sdf") return 0;
	if(code == "pic") return 1;
	if(code == "msg") return 2;
	if(code == "ex1") return 3;
	if(code == "ex2") return 4;
	if(code == "goto") return 5;
	error = expect_dat;
	return -1;
}

int max_values_for_field(int field) {
	switch(field) {
		case 0: case 1: return 2;
		case 2: case 3: case 4: return 3;
		case 5: return 1;
		default: return 0;
	}
}

void set_field(cSpecial& spec, int field, int index, int value) {
	switch(field) {
		case 0:
			if(index == 0) spec.sd1 = value;
			else spec.sd2 = value;
			break;
		case 1:
			if(index == 0) spec.pic = value;
			else spec.pictype = value;
			break;
		case 2:
			if(index == 0) spec.m1 = value;
			else if(index == 1) spec.m2 = value;
			else spec.m3 = value;
			break;
		case 3:
			if(index == 0) spec.ex1a = value;
			else if(index == 1) spec.ex1b = value;
			else spec.ex1c = value;
			break;
		case 4:
			if(index == 0) spec.ex2a = value;
			else if(index == 1) spec.ex2b = value;
			else spec.ex2c = value;
			break;
		case 5:
			spec.jumpto = value;
			break;
	}
}

[[noreturn]] void throwXmlBadValue(xml::Attribute& attr, const std::string& fname) {
	throw xBadVal("node", attr.Name(), attr.Value(), attr.Row(), attr.Column(), fname);
}

template<typename T>
T parseXmlNumber(const std::string& value, xml::Attribute& attr, const std::string& fname) {
	try {
		return util::lexical_cast<T>(value);
	} catch(const util::bad_lexical_cast&) {
		throwXmlBadValue(attr, fname);
	}
}

std::vector<short> parseXmlNumbers(xml::Attribute& attr, int maxValues, const std::string& fname) {
	std::vector<short> values;
	size_t start = 0;
	while(true) {
		if(values.size() >= static_cast<size_t>(maxValues)) throwXmlBadValue(attr, fname);
		size_t comma = attr.Value().find(',', start);
		values.push_back(parseXmlNumber<short>(attr.Value().substr(start, comma - start), attr, fname));
		if(comma == std::string::npos) break;
		start = comma + 1;
	}
	return values;
}

} // namespace

std::map<size_t, cSpecial> SpecialParser::parse(std::string code, std::string context) {
	std::map<size_t, cSpecial> specials;
	std::map<std::string, int> defs;
	int cur_node = -1;
	bool in_block = false;
	cSpecial cur_spec;

	auto finish_block = [&] {
		if(in_block) {
			specials[static_cast<size_t>(cur_node)] = cur_spec;
			in_block = false;
		}
	};

	std::istringstream input(code);
	std::string raw;
	int line_no = 0;
	while(std::getline(input, raw)) {
		line_no++;
		auto comment = raw.find('#');
		if(comment != std::string::npos) raw.erase(comment);
		size_t first = raw.find_first_not_of(" \t\r");
		if(first == std::string::npos) continue;

		std::string line = raw.substr(first);
		size_t pos = 0;

		try {
			if(line[0] == '@') {
				finish_block();
				pos = 1;
				skip_ws(line, pos);
				size_t symbol_start = pos;
				std::string opcode = read_symbol(line, pos);
				if(opcode.empty()) throw std::pair<eParseError, size_t>{expect_op, pos};
				auto found = opcode_map().find(opcode);
				if(found == opcode_map().end())
					throw std::pair<eParseError, size_t>{expect_op, symbol_start};

				skip_ws(line, pos);
				if(pos < line.size() && line[pos] == '=') {
					pos++;
					try {
						cur_node = read_int(line, pos);
					} catch(const std::pair<eParseError, size_t>&) {
						throw std::pair<eParseError, size_t>{expect_int, pos};
					}
				} else {
					cur_node++;
				}
				skip_ws(line, pos);
				if(pos < line.size()) throw std::pair<eParseError, size_t>{expect_nl, pos};

				in_block = true;
				init_special(cur_spec, found->second);
			} else if(line.compare(0, 3, "def") == 0 && (line.size() == 3 || std::isspace(static_cast<unsigned char>(line[3])))) {
				pos = 3;
				skip_ws(line, pos);
				size_t symbol_start = pos;
				std::string symbol = read_symbol(line, pos);
				if(symbol.empty()) throw std::pair<eParseError, size_t>{expect_sym, symbol_start};
				skip_ws(line, pos);
				if(pos >= line.size() || line[pos] != '=')
					throw std::pair<eParseError, size_t>{expect_eq, pos};
				pos++;
				int value;
				try {
					value = read_int(line, pos);
				} catch(const std::pair<eParseError, size_t>&) {
					throw std::pair<eParseError, size_t>{expect_int, pos};
				}
				skip_ws(line, pos);
				if(pos < line.size()) throw std::pair<eParseError, size_t>{expect_nl, pos};
				if(defs.count(symbol))
					throw std::pair<eParseError, size_t>{double_def, symbol_start};
				defs.emplace(symbol, value);
			} else {
				if(!in_block)
					throw std::pair<eParseError, size_t>{expect_op, 0};

				size_t code_start = pos;
				std::string data_code = read_symbol(line, pos);
				eParseError code_error = generic_error;
				int field = field_index_for_code(data_code, code_error);
				if(field < 0)
					throw std::pair<eParseError, size_t>{code_error, code_start};

				int max_values = max_values_for_field(field);
				int value_index = 0;
				while(true) {
					skip_ws(line, pos);
					if(pos >= line.size()) break;
					if(value_index >= max_values)
						throw std::pair<eParseError, size_t>{expect_nl, pos};

					size_t value_start = pos;
					int value;
					if(is_value_char(line[pos])) {
						try {
							value = read_int(line, pos);
						} catch(const std::pair<eParseError, size_t>&) {
							throw std::pair<eParseError, size_t>{expect_int, value_start};
						}
					} else {
						std::string symbol = read_symbol(line, pos);
						auto found = defs.find(symbol);
						if(found == defs.end())
							throw std::pair<eParseError, size_t>{expect_val, value_start};
						value = found->second;
					}
					set_field(cur_spec, field, value_index, value);
					value_index++;

					skip_ws(line, pos);
					if(pos >= line.size()) break;
					if(line[pos] != ',')
						throw std::pair<eParseError, size_t>{expect_nl, pos};
					pos++;
				}
			}
		} catch(const std::pair<eParseError, size_t>& err) {
			size_t error_pos = err.second;
			std::string found;
			if(error_pos < line.size()) {
				size_t end = error_pos;
				while(end < line.size() && !std::isspace(static_cast<unsigned char>(line[end])) && line[end] != ',')
					end++;
				found = line.substr(error_pos, end - error_pos);
			}
			throw xSpecParseError(found, err.first, line_no, static_cast<int>(error_pos), context);
		}
	}
	finish_block();
	return specials;
}

std::map<size_t, cSpecial> SpecialParser::parseXml(xml::Element& data) {
	using namespace xml;
	std::map<size_t, cSpecial> specials;
	std::string fname, type;
	data.GetDocument()->GetValue(&fname);
	Iterator<Element> elem;
	int cur_node = -1;
	for(elem = elem.begin(&data); elem != elem.end(); elem++) {
		elem->GetValue(&type);
		if(type != "node") throw xBadNode(type, elem->Row(), elem->Column(), fname);
		cSpecial spec;
		bool got_id = false;
		Iterator<Attribute> attr;
		for(attr = attr.begin(elem.Get()); attr != attr.end(); attr++) {
			std::string name, val;
			attr->GetName(&name);
			attr->GetValue(&val);
			if(name == "id") {
				int id = parseXmlNumber<int>(val, *attr, fname);
				if(id < 0) throw xBadVal(type, name, val, attr->Row(), attr->Column(), fname);
				cur_node = id;
				got_id = true;
			} else if(name == "type") {
				auto found = opcode_map().find(val);
				if(found == opcode_map().end()) throw xBadVal(type, name, val, attr->Row(), attr->Column(), fname);
				spec.type = found->second;
			} else {
				eParseError error = generic_error;
				int field = field_index_for_code(name, error);
				if(field < 0) throw xBadAttr(type, name, attr->Row(), attr->Column(), fname);
				std::vector<short> values = parseXmlNumbers(*attr, max_values_for_field(field), fname);
				for(size_t i = 0; i < values.size(); i++)
					set_field(spec, field, i, values[i]);
			}
		}
		Iterator<Element> child;
		for(child = child.begin(elem.Get()); child != child.end(); child++) {
			child->GetValue(&type);
			throw xBadNode(type, child->Row(), child->Column(), fname);
		}
		if(!got_id) cur_node++;
		specials[static_cast<size_t>(cur_node)] = spec;
	}
	return specials;
}

const char*const xSpecParseError::messages[NUM_PARSE_ERR] = {
	"Unable to parse special node due to unexpected token - ",
	"Redefinition of symbol ",
	"opcode",
	"identifier",
	"one of ['sdf', 'msg', 'pic', 'ex1', 'ex2', 'goto']",
	"'='",
	"integer",
	"value (integer or known symbol)",
	"end of line",
};

xSpecParseError::xSpecParseError(std::string found, eParseError expect, int line, int col, std::string file) :
	found(found),
	err(expect),
	line(line),
	col(col),
	file(file) {}

const char* xSpecParseError::what() const noexcept {
	if(msg.empty()) {
		std::stringstream msgbld;
		if(err > double_def)
			msgbld << "Expected ";
		msgbld << messages[err];
		if(err > double_def)
			msgbld << " but ";
		if(err != double_def)
			msgbld << "found ";
		msgbld << "'" << found << "' (in " << file << '@' << line << ':' << col << ')';
		msg = msgbld.str();
	}
	return msg.c_str();
}

void test_special_parse(std::string file); // Suppress "no prototype" warning
void test_special_parse(std::string file) {
	std::ostringstream code;
	std::ifstream fin(file);
	code << fin.rdbuf();
	fin.close();
	SpecialParser parser;
	auto specials = parser.parse(code.str(), file);
	std::ofstream fout(file + ".out");
	for(auto p : specials) {
		fout << "Special node ID " << p.first << ":\n";
		fout << "  Type: " << (*p.second.type).opcode() << '\n';
		fout << "  SDF: (" << p.second.sd1 << ',' << p.second.sd2 << ")\n";
		fout << "  Message: (" << p.second.m1 << ',' << p.second.m2 << ',' << p.second.m3 << ")\n";
		fout << "  Pic: " << p.second.pic << '@' << p.second.pictype << '\n';
		fout << "  Extra 1a: " << p.second.ex1a << '\n';
		fout << "  Extra 1b: " << p.second.ex1b << '\n';
		fout << "  Extra 1c: " << p.second.ex1c << '\n';
		fout << "  Extra 2a: " << p.second.ex2a << '\n';
		fout << "  Extra 2b: " << p.second.ex2b << '\n';
		fout << "  Extra 2c: " << p.second.ex2c << '\n';
		fout << "  Jump To: " << p.second.jumpto << "\n\n";
	}
	fout.close();
}
