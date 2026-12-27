//
//  special_parse.hpp
//  BoE
//
//  Created by Celtic Minstrel on 14-12-02.
//

#ifndef BoE_special_parse_hpp
#define BoE_special_parse_hpp

#include "scenario/special.hpp"
#include <exception>
#include <map>
#include <string>

namespace xml { class Element; }

enum eParseError {
	generic_error,
	double_def,
	expect_op,
	expect_sym,
	expect_dat,
	expect_eq,
	expect_int,
	expect_val,
	expect_nl,
	NUM_PARSE_ERR
};

class SpecialParser {
public:
	std::map<size_t, cSpecial> parse(std::string code, std::string context);
	std::map<size_t, cSpecial> parseXml(xml::Element& data);
};

class xSpecParseError : public std::exception {
	static const char*const messages[NUM_PARSE_ERR];
	eParseError err;
	int line, col;
	std::string found, file;
	mutable std::string msg;
public:
	xSpecParseError(std::string found, eParseError expect, int line, int col, std::string file);
	const char* what() const noexcept override;
};

#endif
