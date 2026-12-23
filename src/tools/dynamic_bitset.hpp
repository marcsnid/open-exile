//
//  dynamic_bitset.hpp
//  A small dynamic bit vector replacing DynamicBitset.
//
//  The stream format intentionally matches DynamicBitset: the most
//  significant bit is written first, and bit 0 is the last character read.
//

#ifndef OBOE_DYNAMIC_BITSET_HPP
#define OBOE_DYNAMIC_BITSET_HPP

#include <algorithm>
#include <cstddef>
#include <istream>
#include <ostream>
#include <string>
#include <vector>

class DynamicBitset {
	std::vector<bool> bits;
public:
	using size_type = std::size_t;

	DynamicBitset() = default;
	explicit DynamicBitset(size_type size) : bits(size, false) {}
	DynamicBitset(size_type size, bool value) : bits(size, value) {}
	DynamicBitset(size_type size, unsigned long long value) : bits(size, false) {
		for(size_type i = 0; i < size && i < 64; ++i)
			bits[i] = (value >> i) & 1ULL;
	}

	size_type size() const { return bits.size(); }
	bool empty() const { return bits.empty(); }

	void resize(size_type size, bool value = false) {
		bits.resize(size, value);
	}

	void clear() {
		bits.clear();
	}

	class reference {
		DynamicBitset& owner;
		size_type index;
	public:
		reference(DynamicBitset& owner, size_type index) : owner(owner), index(index) {}

		operator bool() const {
			return index < owner.bits.size() && owner.bits[index];
		}

		reference& operator=(bool value) {
			owner.set(index, value);
			return *this;
		}

		reference& operator=(const reference& other) {
			return *this = static_cast<bool>(other);
		}
	};

	reference operator[](size_type i) {
		return reference(*this, i);
	}

	bool operator[](size_type i) const {
		return i < bits.size() && bits[i];
	}

	void set() {
		std::fill(bits.begin(), bits.end(), true);
	}

	void set(size_type i, bool value = true) {
		if(i >= bits.size()) bits.resize(i + 1, false);
		bits[i] = value;
	}

	void reset() {
		std::fill(bits.begin(), bits.end(), false);
	}

	void reset(size_type i) {
		if(i < bits.size()) bits[i] = false;
	}

	bool test(size_type i) const {
		return (*this)[i];
	}

	bool any() const {
		return std::any_of(bits.begin(), bits.end(), [](bool b) { return b; });
	}

	bool none() const {
		return !any();
	}

	size_type count() const {
		return static_cast<size_type>(std::count(bits.begin(), bits.end(), true));
	}

	friend bool operator==(const DynamicBitset& a, const DynamicBitset& b) {
		return a.bits == b.bits;
	}

	friend bool operator!=(const DynamicBitset& a, const DynamicBitset& b) {
		return !(a == b);
	}

	friend std::ostream& operator<<(std::ostream& out, const DynamicBitset& value) {
		for(size_type i = value.bits.size(); i > 0; --i) {
			out << (value.bits[i - 1] ? '1' : '0');
		}
		return out;
	}

	friend std::istream& operator>>(std::istream& in, DynamicBitset& value) {
		std::string token;
		in >> token;
		if(!in) return in;
		value.bits.assign(token.size(), false);
		for(size_type i = 0; i < token.size(); ++i) {
			char c = token[token.size() - 1 - i];
			if(c == '1') value.bits[i] = true;
			else if(c != '0') {
				in.setstate(std::ios::failbit);
				return in;
			}
		}
		return in;
	}
};

#endif
