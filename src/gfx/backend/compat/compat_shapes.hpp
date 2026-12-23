//
//  compat_shapes.hpp
//  BoE — SDL3 shape helpers used by the transitional SDL3 backend
//

#ifndef BOE_GFX_BACKEND_COMPAT_SHAPES_HPP
#define BOE_GFX_BACKEND_COMPAT_SHAPES_HPP

#include <cmath>
#include <numbers>
#include <iostream>
#include <utility>

#include <ui/Graphics/Shape.hpp>
#include <boost/math/constants/constants.hpp>

namespace boe {
namespace gfx {
namespace compat {

using pt_idx_t = decltype(std::declval<ui::Shape>().getPointCount());

class EllipseShape : public ui::Shape {
	int points;
	float a, b;
public:
	explicit EllipseShape(ui::Vector2f size, pt_idx_t points = 30) : points(points) {
		a = size.x / 2.0f;
		b = size.y / 2.0f;
		update();
	}

	pt_idx_t getPointCount() const override {
		return points;
	}

	ui::Vector2f getPoint(pt_idx_t i) const override {
		float t = i * 2 * std::numbers::pi_v<float> / points;
		return ui::Vector2f(a + a * std::sin(t), b + b * std::cos(t));
	}
};

class RoundRectShape : public ui::Shape {
	int points;
	float w, h, r;
public:
	RoundRectShape(ui::Vector2f size, float cornerRadius, pt_idx_t points = 32) : points(points / 4) {
		w = size.x;
		h = size.y;
		r = cornerRadius;
		update();
	}

	pt_idx_t getPointCount() const override {
		return points * 4;
	}

	ui::Vector2f getPoint(pt_idx_t i) const override {
		// Walk the perimeter in one direction: top-left corner, then down the
		// left edge, bottom-left, along the bottom, bottom-right, up the right
		// edge, top-right, and back along the top. Each arc must end exactly on
		// the edge the next corner starts from, otherwise the "straight" edges
		// are drawn as diagonals (the old hand-skewed rectangle bug).
		std::size_t corner = i / points;
		// Include both arc endpoints so the next straight edge is exactly
		// horizontal/vertical, not a sub-pixel diagonal.
		float u = static_cast<float>(i % points) / std::max(1, points - 1);
		const float pi = std::numbers::pi_v<float>;
		const float half_pi = 0.5f * pi;
		float base;
		ui::Vector2f center;
		switch(corner) {
			case 0: // top-left: (r, 0) -> (0, r)
				center = {r, r};
				base = 1.5f * pi;
				break;
			case 1: // bottom-left: (0, h-r) -> (r, h)
				center = {r, h - r};
				base = pi;
				break;
			case 2: // bottom-right: (w-r, h) -> (w, h-r)
				center = {w - r, h - r};
				base = half_pi;
				break;
			default: // top-right: (w, r) -> (w-r, 0)
				center = {w - r, r};
				base = 0.0f;
				break;
		}
		// All four arcs sweep clockwise in screen coordinates (y down), which
		// is the direction that connects each arc to the next straight edge.
		float ang = base - u * half_pi;
		return {center.x + r * std::cos(ang), center.y + r * std::sin(ang)};
	}
};

} // namespace compat
} // namespace gfx
} // namespace boe

#endif
