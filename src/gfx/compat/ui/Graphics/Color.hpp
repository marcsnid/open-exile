#pragma once
#include <ui/Config.hpp>

namespace ui {
class Color {
public:
	Uint8 r = 0, g = 0, b = 0, a = 255;
	constexpr Color() : r(0), g(0), b(0), a(255) {}
	constexpr Color(Uint8 red, Uint8 green, Uint8 blue, Uint8 alpha = 255)
		: r(red), g(green), b(blue), a(alpha) {}
	constexpr Uint32 toInteger() const { return (Uint32(r) << 24) | (Uint32(g) << 16) | (Uint32(b) << 8) | Uint32(a); }
	static const Color Black, White, Red, Green, Blue, Yellow, Magenta, Cyan, Transparent;
};
inline bool operator==(const Color& x, const Color& y) { return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a; }
inline bool operator!=(const Color& x, const Color& y) { return !(x == y); }
}
