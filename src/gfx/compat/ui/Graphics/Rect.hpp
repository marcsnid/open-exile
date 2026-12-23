#pragma once
// SDL3-backed replacement for SDL3's Rect template. Same members and helpers
// as the original so the game code that touches it needs no changes.

#include <ui/Config.hpp>
#include <ui/System.hpp>

#include <algorithm>

namespace ui {

template <typename T>
class Rect {
public:
	Rect() : left(0), top(0), width(0), height(0) {}
	Rect(T left, T top, T width, T height) : left(left), top(top), width(width), height(height) {}

	template <typename U>
	explicit Rect(const Rect<U>& other)
		: left(static_cast<T>(other.left)), top(static_cast<T>(other.top)),
		  width(static_cast<T>(other.width)), height(static_cast<T>(other.height)) {}

	bool contains(T x, T y) const {
		T minX = std::min(left, static_cast<T>(left + width));
		T maxX = std::max(left, static_cast<T>(left + width));
		T minY = std::min(top, static_cast<T>(top + height));
		T maxY = std::max(top, static_cast<T>(top + height));
		return x >= minX && x < maxX && y >= minY && y < maxY;
	}

	bool contains(const Vector2<T>& point) const { return contains(point.x, point.y); }

	bool intersects(const Rect<T>& other) const {
		T r1MinX = std::min(left, static_cast<T>(left + width));
		T r1MaxX = std::max(left, static_cast<T>(left + width));
		T r1MinY = std::min(top, static_cast<T>(top + height));
		T r1MaxY = std::max(top, static_cast<T>(top + height));
		T r2MinX = std::min(other.left, static_cast<T>(other.left + other.width));
		T r2MaxX = std::max(other.left, static_cast<T>(other.left + other.width));
		T r2MinY = std::min(other.top, static_cast<T>(other.top + other.height));
		T r2MaxY = std::max(other.top, static_cast<T>(other.top + other.height));

		T interLeft = std::max(r1MinX, r2MinX);
		T interTop = std::max(r1MinY, r2MinY);
		T interRight = std::min(r1MaxX, r2MaxX);
		T interBottom = std::min(r1MaxY, r2MaxY);
		return interLeft < interRight && interTop < interBottom;
	}

	T left, top, width, height;
};

template <typename T>
bool operator==(const Rect<T>& a, const Rect<T>& b) {
	return a.left == b.left && a.top == b.top && a.width == b.width && a.height == b.height;
}

template <typename T>
bool operator!=(const Rect<T>& a, const Rect<T>& b) { return !(a == b); }

using IntRect = Rect<int>;
using FloatRect = Rect<float>;

} // namespace ui
