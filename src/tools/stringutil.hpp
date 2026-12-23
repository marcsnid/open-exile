//
//  stringutil.hpp
//  Small string and lexical-cast utilities.
//

#ifndef OBOE_STRINGUTIL_HPP
#define OBOE_STRINGUTIL_HPP

#include <algorithm>
#include <cctype>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace util {

struct bad_lexical_cast : std::runtime_error {
	explicit bad_lexical_cast(const std::string& what) : std::runtime_error(what) {}
};

template<typename T>
std::string to_string(const T& value) {
	if constexpr(std::is_same_v<T, std::string>) {
		return value;
	} else if constexpr(std::is_same_v<T, std::string_view>) {
		return std::string(value);
	} else if constexpr(std::is_same_v<T, const char*> || std::is_same_v<T, char*> || std::is_same_v<T, char>) {
		if constexpr(std::is_same_v<T, char>)
			return std::string(1, value);
		else
			return std::string(value);
	} else {
		// Use the stream formatter for everything else so that enums, floats,
		// and char-like types match util::lexical_cast's output exactly.
		std::ostringstream out;
		out << value;
		return out.str();
	}
}

template<typename T, typename S>
T lexical_cast(const S& source) {
	if constexpr(std::is_same_v<T, std::string>) {
		return to_string(source);
	} else {
		const std::string str = to_string(source);
		std::istringstream in(str);
		T value{};
		in >> value;
		if(!in) {
			throw bad_lexical_cast("Cannot parse '" + str + "'");
		}
		// Match util::lexical_cast's requirement that the whole value be consumed.
		char trailing;
		if(in >> trailing && !std::isspace(static_cast<unsigned char>(trailing))) {
			throw bad_lexical_cast("Trailing characters after '" + str + "'");
		}
		return value;
	}
}

inline void to_lower(std::string& str) {
	std::ranges::transform(str, str.begin(), [](unsigned char c) {
		return static_cast<char>(std::tolower(c));
	});
}

inline std::string to_lower_copy(std::string str) {
	to_lower(str);
	return str;
}

inline void trim_left(std::string& str) {
	auto first = std::ranges::find_if_not(str, [](unsigned char c) { return std::isspace(c); });
	str.erase(str.begin(), first);
}

inline void trim_right(std::string& str) {
	auto last = std::ranges::find_if_not(str.rbegin(), str.rend(), [](unsigned char c) {
		return std::isspace(c);
	}).base();
	str.erase(last, str.end());
}

inline void trim(std::string& str) {
	trim_left(str);
	trim_right(str);
}

inline std::string trimmed(std::string str) {
	trim(str);
	return str;
}

// Approximates the legacy parser's whitespace condensing: strip leading/trailing
// whitespace and collapse internal runs to a single space.
inline std::string condense_whitespace(const std::string& str) {
	std::string result;
	result.reserve(str.size());
	bool pending_space = false;
	for(unsigned char c : str) {
		if(std::isspace(c)) {
			pending_space = !result.empty();
		} else {
			if(pending_space) result += ' ';
			pending_space = false;
			result += static_cast<char>(c);
		}
	}
	return result;
}

inline void replace_first(std::string& str, std::string_view find, std::string_view replace) {
	if(find.empty()) return;
	auto pos = str.find(find);
	if(pos != std::string::npos) {
		str.replace(pos, find.size(), replace);
	}
}

inline std::string erase_all_copy(std::string str, std::string_view erase) {
	if(erase.empty()) return str;
	std::string result;
	result.reserve(str.size());
	size_t start = 0;
	while(true) {
		auto pos = str.find(erase, start);
		if(pos == std::string::npos) {
			result.append(str, start, std::string::npos);
			break;
		}
		result.append(str, start, pos - start);
		start = pos + erase.size();
	}
	return result;
}

inline void split(std::vector<std::string>& result, const std::string& str, std::string_view delimiters) {
	result.clear();
	size_t start = 0;
	while(start <= str.size()) {
		auto pos = str.find_first_of(delimiters, start);
		if(pos == std::string::npos) {
			result.push_back(str.substr(start));
			break;
		}
		result.push_back(str.substr(start, pos - start));
		start = pos + 1;
	}
}

inline bool starts_with(std::string_view str, std::string_view prefix) {
	return str.starts_with(prefix);
}

inline bool ends_with(std::string_view str, std::string_view suffix) {
	return str.ends_with(suffix);
}

} // namespace util

#endif
