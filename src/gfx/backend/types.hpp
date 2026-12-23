//
//  types.hpp
//  BoE — backend-agnostic presentation types
//
//  These types are intentionally small and do not depend on SDL3 or SDL.
//  The goal is to let the game/UI code describe drawing and input without
//  knowing which graphics backend is active.
//

#ifndef BOE_GFX_BACKEND_TYPES_HPP
#define BOE_GFX_BACKEND_TYPES_HPP

#include <cstdint>

namespace boe {
namespace gfx {

struct Color {
	uint8_t r = 0, g = 0, b = 0, a = 255;

	constexpr Color() = default;
	constexpr Color(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255)
		: r(r), g(g), b(b), a(a) {}
};

constexpr Color BLACK{0, 0, 0, 255};
constexpr Color WHITE{255, 255, 255, 255};
constexpr Color TRANSPARENT{0, 0, 0, 0};

// Half-open rectangle: right/bottom are exclusive.
struct Rect {
	int left = 0, top = 0, right = 0, bottom = 0;

	constexpr Rect() = default;
	constexpr Rect(int left, int top, int right, int bottom)
		: left(left), top(top), right(right), bottom(bottom) {}

	constexpr int width() const { return right - left; }
	constexpr int height() const { return bottom - top; }
	constexpr bool empty() const { return right <= left || bottom <= top; }

	Rect& inset(int dx, int dy) {
		left += dx; right -= dx;
		top += dy; bottom -= dy;
		return *this;
	}
	Rect& offset(int dx, int dy) {
		left += dx; right += dx;
		top += dy; bottom += dy;
		return *this;
	}
};

enum class BlendMode {
	None,
	Alpha,
	Add,
	Multiply,
};

// Opaque handles. Backends derive from these and downcast.
class Texture {
public:
	virtual ~Texture() = default;
	virtual int width() const = 0;
	virtual int height() const = 0;
};

class Font {
public:
	virtual ~Font() = default;
	virtual int height() const = 0;
};

class RenderTarget {
public:
	virtual ~RenderTarget() = default;
	virtual int width() const = 0;
	virtual int height() const = 0;
};

enum class InputType {
	Quit,
	KeyDown,
	KeyUp,
	MouseDown,
	MouseUp,
	MouseMove,
	MouseWheel,
	Resize,
	FocusGained,
	FocusLost,
	TextInput,
};

struct InputEvent {
	InputType type = InputType::Quit;
	int key = 0;          // backend-neutral key code (SDL keycode for now)
	int mouse_button = 0; // 1 = left, 2 = middle, 3 = right
	int x = 0, y = 0;     // mouse position, or window size for Resize
	int dx = 0, dy = 0;   // wheel delta
	bool shift = false, ctrl = false, alt = false, meta = false;
	char text[32] = {};
};

} // namespace gfx
} // namespace boe

#endif
