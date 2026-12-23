#pragma once
// SDL3-backed replacement for the parts of SDL3/System the game actually
// uses: Time, Clock, sleep, String, InputStream and the vector typedefs.
// Everything here lives in namespace ui to keep the call sites unchanged;
// nothing from the real SDL3 library is referenced.

#include <ui/Config.hpp>

#include <SDL3/SDL.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

namespace ui {

// ---------------------------------------------------------------- Vector2/3

template <typename T>
class Vector2 {
public:
	Vector2() : x(0), y(0) {}
	Vector2(T x, T y) : x(x), y(y) {}
	template <typename U>
	explicit Vector2(const Vector2<U>& other) : x(static_cast<T>(other.x)), y(static_cast<T>(other.y)) {}

	T x, y;
};

template <typename T>
Vector2<T> operator-(const Vector2<T>& v) { return Vector2<T>(-v.x, -v.y); }

template <typename T>
Vector2<T>& operator+=(Vector2<T>& a, const Vector2<T>& b) {
	a.x += b.x; a.y += b.y;
	return a;
}

template <typename T>
Vector2<T>& operator-=(Vector2<T>& a, const Vector2<T>& b) {
	a.x -= b.x; a.y -= b.y;
	return a;
}

template <typename T>
Vector2<T> operator+(const Vector2<T>& a, const Vector2<T>& b) { return Vector2<T>(a.x + b.x, a.y + b.y); }

template <typename T>
Vector2<T> operator-(const Vector2<T>& a, const Vector2<T>& b) { return Vector2<T>(a.x - b.x, a.y - b.y); }

template <typename T>
Vector2<T> operator*(const Vector2<T>& a, T scalar) { return Vector2<T>(a.x * scalar, a.y * scalar); }

template <typename T>
Vector2<T> operator*(T scalar, const Vector2<T>& a) { return a * scalar; }

template <typename T>
Vector2<T>& operator*=(Vector2<T>& a, T scalar) {
	a.x *= scalar; a.y *= scalar;
	return a;
}

template <typename T>
Vector2<T> operator/(const Vector2<T>& a, T scalar) { return Vector2<T>(a.x / scalar, a.y / scalar); }

template <typename T>
Vector2<T>& operator/=(Vector2<T>& a, T scalar) {
	a.x /= scalar; a.y /= scalar;
	return a;
}

template <typename T>
bool operator==(const Vector2<T>& a, const Vector2<T>& b) { return a.x == b.x && a.y == b.y; }

template <typename T>
bool operator!=(const Vector2<T>& a, const Vector2<T>& b) { return !(a == b); }

template <typename T>
class Vector3 {
public:
	Vector3() : x(0), y(0), z(0) {}
	Vector3(T x, T y, T z) : x(x), y(y), z(z) {}
	template <typename U>
	explicit Vector3(const Vector3<U>& other)
		: x(static_cast<T>(other.x)), y(static_cast<T>(other.y)), z(static_cast<T>(other.z)) {}

	T x, y, z;
};

template <typename T>
Vector3<T> operator+(const Vector3<T>& a, const Vector3<T>& b) { return Vector3<T>(a.x + b.x, a.y + b.y, a.z + b.z); }

template <typename T>
Vector3<T> operator-(const Vector3<T>& a, const Vector3<T>& b) { return Vector3<T>(a.x - b.x, a.y - b.y, a.z - b.z); }

template <typename T>
bool operator==(const Vector3<T>& a, const Vector3<T>& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

template <typename T>
bool operator!=(const Vector3<T>& a, const Vector3<T>& b) { return !(a == b); }

using Vector2f = Vector2<float>;
using Vector2i = Vector2<int>;
using Vector2u = Vector2<unsigned int>;
using Vector3f = Vector3<float>;
using Vector3i = Vector3<int>;

// ---------------------------------------------------------------- Time

class Time {
public:
	Time() : microseconds_(0) {}

	float asSeconds() const { return microseconds_ / 1000000.0f; }
	Int32 asMilliseconds() const { return static_cast<Int32>(microseconds_ / 1000); }
	Int64 asMicroseconds() const { return microseconds_; }

	static const Time Zero;

private:
	explicit Time(Int64 microseconds) : microseconds_(microseconds) {}
	friend Time microseconds(Int64);
	friend Time milliseconds(Int32);
	friend Time seconds(float);

	Int64 microseconds_;
};

inline const Time Time::Zero = Time();

inline Time microseconds(Int64 amount) { return Time(amount); }
inline Time milliseconds(Int32 amount) { return Time(static_cast<Int64>(amount) * 1000); }
inline Time seconds(float amount) { return Time(static_cast<Int64>(amount * 1000000.0f)); }

inline bool operator==(Time a, Time b) { return a.asMicroseconds() == b.asMicroseconds(); }
inline bool operator!=(Time a, Time b) { return !(a == b); }
inline bool operator<(Time a, Time b) { return a.asMicroseconds() < b.asMicroseconds(); }
inline bool operator>(Time a, Time b) { return b < a; }
inline bool operator<=(Time a, Time b) { return !(b < a); }
inline bool operator>=(Time a, Time b) { return !(a < b); }

inline Time operator-(Time a) { return microseconds(-a.asMicroseconds()); }

inline Time operator+(Time a, Time b) { return microseconds(a.asMicroseconds() + b.asMicroseconds()); }
inline Time operator-(Time a, Time b) { return microseconds(a.asMicroseconds() - b.asMicroseconds()); }
inline Time& operator+=(Time& a, Time b) { return a = a + b; }
inline Time& operator-=(Time& a, Time b) { return a = a - b; }

inline Time operator*(Time a, float scalar) { return seconds(a.asSeconds() * scalar); }
inline Time operator*(Time a, Int64 scalar) { return microseconds(a.asMicroseconds() * scalar); }
inline Time operator*(float scalar, Time a) { return a * scalar; }
inline Time operator*(Int64 scalar, Time a) { return a * scalar; }
inline Time operator/(Time a, float scalar) { return seconds(a.asSeconds() / scalar); }
inline Time operator/(Time a, Int64 scalar) { return microseconds(a.asMicroseconds() / scalar); }
inline float operator/(Time a, Time b) { return a.asSeconds() / b.asSeconds(); }
inline Time& operator*=(Time& a, float scalar) { return a = a * scalar; }
inline Time& operator*=(Time& a, Int64 scalar) { return a = a * scalar; }
inline Time& operator/=(Time& a, float scalar) { return a = a / scalar; }
inline Time& operator/=(Time& a, Int64 scalar) { return a = a / scalar; }

// ---------------------------------------------------------------- Clock

class Clock {
public:
	Clock() : start_(std::chrono::steady_clock::now()) {}

	Time getElapsedTime() const {
		auto delta = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - start_);
		return microseconds(delta.count());
	}

	Time restart() {
		Time elapsed = getElapsedTime();
		start_ = std::chrono::steady_clock::now();
		return elapsed;
	}

private:
	std::chrono::steady_clock::time_point start_;
};

inline void sleep(Time duration) {
	std::this_thread::sleep_for(std::chrono::microseconds(duration.asMicroseconds()));
}

// ---------------------------------------------------------------- String

// A UTF-32 string, like ui::String was. The game only touches this through
// ui::Text, but a few call sites index into it directly.
class String {
public:
	static const std::size_t InvalidPos = static_cast<std::size_t>(-1);

	String() = default;
	String(const String&) = default;
	String& operator=(const String&) = default;
	String(const char* ansi) { fromUtf8(ansi, ansi + std::char_traits<char>::length(ansi)); }
	String(const std::string& utf8) { fromUtf8(utf8.begin(), utf8.end()); }

	template <typename Iter>
	static String fromUtf8(Iter begin, Iter end) {
		String result;
		Uint32 codepoint = 0;
		int remaining = 0;
		for(Iter it = begin; it != end; ++it) {
			Uint32 byte = static_cast<Uint32>(static_cast<unsigned char>(*it));
			if(remaining == 0) {
				if(byte < 0x80) {
					result.str.push_back(static_cast<char32_t>(byte));
				} else if((byte & 0xE0) == 0xC0) {
					codepoint = byte & 0x1F;
					remaining = 1;
				} else if((byte & 0xF0) == 0xE0) {
					codepoint = byte & 0x0F;
					remaining = 2;
				} else if((byte & 0xF8) == 0xF0) {
					codepoint = byte & 0x07;
					remaining = 3;
				} // else: stray continuation byte, drop it
			} else {
				if((byte & 0xC0) == 0x80) {
					codepoint = (codepoint << 6) | (byte & 0x3F);
					if(--remaining == 0) result.str.push_back(static_cast<char32_t>(codepoint));
				} else {
					remaining = 0; // broken sequence, restart
				}
			}
		}
		return result;
	}

	std::string toUtf8() const {
		std::string out;
		out.reserve(str.size() * 4);
		for(char32_t c : str) {
			Uint32 cp = static_cast<Uint32>(c);
			if(cp < 0x80) {
				out.push_back(static_cast<char>(cp));
			} else if(cp < 0x800) {
				out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			} else if(cp < 0x10000) {
				out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			} else {
				out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			}
		}
		return out;
	}

	std::string toAnsiString() const { return toUtf8(); }

	String substring(std::size_t pos, std::size_t count = static_cast<std::size_t>(-1)) const {
		return substringImpl(*this, pos, count);
	}

	bool isEmpty() const { return str.empty(); }
	std::size_t getSize() const { return str.size(); }
	void clear() { str.clear(); }

	Uint32 operator[](std::size_t index) const {
		return index < str.size() ? static_cast<Uint32>(str[index]) : 0;
	}

	bool operator==(const String& other) const { return str == other.str; }
	bool operator!=(const String& other) const { return !(str == other.str); }
	bool operator<(const String& other) const { return str < other.str; }

private:
	explicit String(std::u32string s) : str(std::move(s)) {}

	std::u32string str;

	friend String substringImpl(const String& s, std::size_t pos, std::size_t count);
};

inline String substringImpl(const String& s, std::size_t pos, std::size_t count) {
	String result;
	if(pos < s.str.size()) {
		std::size_t last = (count == static_cast<std::size_t>(-1)) ? s.str.size() : pos + count;
		if(last > s.str.size()) last = s.str.size();
		for(std::size_t i = pos; i < last; ++i) result.str.push_back(s.str[i]);
	}
	return result;
}

// ---------------------------------------------------------------- InputStream

class InputStream {
public:
	virtual ~InputStream() {}
	virtual Int64 read(void* data, Int64 size) = 0;
	virtual Int64 seek(Int64 position) = 0;
	virtual Int64 tell() = 0;
	virtual Int64 getSize() = 0;
};

} // namespace ui
