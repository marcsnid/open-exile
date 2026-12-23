//
//  ui.hpp
//  BoE — SDL3-backed drop-in for the subset of SDL3 2 used by the game.
//
//  This is a migration shim, not the final API. Graphics and windowing are
//  implemented on SDL3 (SDL_Renderer, SDL_image, SDL_ttf). The real SDL3
//  System/Audio headers are still used for time, strings, and sound until
//  those are ported.
//

#ifndef BOE_UI_COMPAT_HPP
#define BOE_UI_COMPAT_HPP

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3_image/SDL_image.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <ui/Config.hpp>
#include <ui/System.hpp>
#include <ui/Graphics/Color.hpp>
#include <ui/Graphics/Rect.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ui {

class Texture;
class Window;
class RenderTarget;
class Shader;

// ---------------------------------------------------------------- Transform

class Transform {
public:
	Transform();
	Transform(float a00, float a01, float a02,
	          float a10, float a11, float a12,
	          float a20, float a21, float a22);
	const float* getMatrix() const { return m; }
	Transform getInverse() const;
	Vector2f transformPoint(const Vector2f& point) const;
	Vector2f transformPoint(float x, float y) const { return transformPoint(Vector2f{x, y}); }
	Transform& combine(const Transform& other);
	Transform& translate(float x, float y);
	Transform& rotate(float angle);
	Transform& scale(float x, float y);
	static const Transform Identity;
private:
	float m[9];
};
Transform operator*(const Transform& left, const Transform& right);
Transform& operator*=(Transform& left, const Transform& right);

// ---------------------------------------------------------------- BlendMode

struct BlendMode {
	enum Factor {
		Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor,
		SrcAlpha, OneMinusSrcAlpha, DstAlpha, OneMinusDstAlpha
	};
	enum Equation { Add, Subtract, ReverseSubtract, Min, Max };

	Factor colorSrcFactor, colorDstFactor;
	Factor alphaSrcFactor, alphaDstFactor;
	Equation colorEquation, alphaEquation;

	constexpr BlendMode()
		: colorSrcFactor(SrcAlpha), colorDstFactor(OneMinusSrcAlpha),
		  alphaSrcFactor(One), alphaDstFactor(OneMinusSrcAlpha),
		  colorEquation(Add), alphaEquation(Add) {}
	constexpr BlendMode(Factor sf, Factor df, Equation eq = Add)
		: colorSrcFactor(sf), colorDstFactor(df), alphaSrcFactor(sf), alphaDstFactor(df),
		  colorEquation(eq), alphaEquation(eq) {}
	constexpr BlendMode(Factor cs, Factor cd, Equation ce, Factor as, Factor ad, Equation ae)
		: colorSrcFactor(cs), colorDstFactor(cd), alphaSrcFactor(as), alphaDstFactor(ad),
		  colorEquation(ce), alphaEquation(ae) {}

	static const BlendMode BlendNone;
	static const BlendMode BlendAlpha;
	static const BlendMode BlendAdd;
	static const BlendMode BlendMultiply;
};
bool operator==(const BlendMode& left, const BlendMode& right);
bool operator!=(const BlendMode& left, const BlendMode& right);

static const BlendMode BlendNone(BlendMode::Zero, BlendMode::One, BlendMode::Add, BlendMode::Zero, BlendMode::One, BlendMode::Add);
static const BlendMode BlendAlpha(BlendMode::SrcAlpha, BlendMode::OneMinusSrcAlpha, BlendMode::Add, BlendMode::One, BlendMode::OneMinusSrcAlpha, BlendMode::Add);
static const BlendMode BlendAdd(BlendMode::SrcAlpha, BlendMode::One, BlendMode::Add, BlendMode::One, BlendMode::One, BlendMode::Add);
static const BlendMode BlendMultiply(BlendMode::DstColor, BlendMode::Zero, BlendMode::Add, BlendMode::DstAlpha, BlendMode::Zero, BlendMode::Add);

// ---------------------------------------------------------------- Vertex

enum PrimitiveType { Points, Lines, LineStrip, LinesStrip = LineStrip, Triangles, TriangleStrip, TriangleFan };

struct Vertex {
	Vector2f position;
	Color color = Color::White;
	Vector2f texCoords;
	Vertex() = default;
	Vertex(const Vector2f& pos) : position(pos) {}
	Vertex(const Vector2f& pos, const Color& col) : position(pos), color(col) {}
	Vertex(const Vector2f& pos, const Color& col, const Vector2f& tex) : position(pos), color(col), texCoords(tex) {}
};

class VertexArray {
public:
	explicit VertexArray(PrimitiveType type = Points, size_t vertexCount = 0);
	size_t getVertexCount() const { return vertices.size(); }
	Vertex& operator[](size_t i) { return vertices[i]; }
	const Vertex& operator[](size_t i) const { return vertices[i]; }
	void clear() { vertices.clear(); }
	void resize(size_t n) { vertices.resize(n); }
	void append(const Vertex& v) { vertices.push_back(v); }
	void setPrimitiveType(PrimitiveType t) { primitiveType = t; }
	PrimitiveType getPrimitiveType() const { return primitiveType; }
	const std::vector<Vertex>& getVertices() const { return vertices; }
private:
	PrimitiveType primitiveType;
	std::vector<Vertex> vertices;
};

// ---------------------------------------------------------------- Shader

class Shader {
public:
	enum Type { Vertex, Fragment, Geometry };
	static Texture* CurrentTexture;
	Shader();
	bool loadFromMemory(const std::string& vertexShader, const std::string& fragmentShader);
	bool loadFromFile(const std::string& filename, Type type);
	void setUniform(const std::string& name, float value) {}
	void setUniform(const std::string& name, int value) {}
	void setUniform(const std::string& name, const Texture& texture) {}
	void setUniform(const std::string& name, const Texture* texture) {}
	std::string vertexSource, fragmentSource;
};

// ---------------------------------------------------------------- RenderStates

class Texture;
class RenderTarget;

struct RenderStates {
	BlendMode blendMode;
	Transform transform;
	const Texture* texture;
	const Shader* shader;

	RenderStates();
	RenderStates(const BlendMode& mode);
	RenderStates(const Transform& xform);
	RenderStates(const Texture* tex);
	RenderStates(const Shader* sh);
	RenderStates(const BlendMode& mode, const Transform& xform, const Texture* tex, const Shader* sh);
	static const RenderStates Default;
};

// ---------------------------------------------------------------- Drawable

class Drawable {
public:
	virtual ~Drawable() = default;
	virtual void draw(RenderTarget& target, const RenderStates& states) const = 0;
};

// ---------------------------------------------------------------- View

class View {
public:
	View();
	View(const Vector2f& center, const Vector2f& size);
	void setCenter(float x, float y) { center = {x, y}; }
	void setCenter(const Vector2f& c) { center = c; }
	const Vector2f& getCenter() const { return center; }
	void setSize(float w, float h) { size = {w, h}; }
	void setSize(const Vector2f& s) { size = s; }
	const Vector2f& getSize() const { return size; }
	void setRotation(float angle) { rotation = angle; }
	float getRotation() const { return rotation; }
	void setViewport(const FloatRect& vp) { viewport = vp; }
	const FloatRect& getViewport() const { return viewport; }
	void reset(const FloatRect& rect);
	void move(float dx, float dy) { center.x += dx; center.y += dy; }
	void zoom(float factor) { size.x *= factor; size.y *= factor; }
	Transform getTransform() const;
	Transform getInverseTransform() const;
private:
	Vector2f center;
	Vector2f size;
	FloatRect viewport;
	float rotation = 0;
};

namespace priv {
SDL_Renderer* mainRenderer();
void setMainRenderer(SDL_Renderer* renderer);
void registerRenderer(SDL_Renderer* renderer);
void unregisterRenderer(SDL_Renderer* renderer);
bool isRendererAlive(SDL_Renderer* renderer);
// Monotonic id of a live renderer (0 if unknown). Renderer pointers can be
// reused after destruction; comparing generations detects that reliably.
Uint64 rendererGeneration(SDL_Renderer* renderer);
// Number of GPU textures currently cached for the given renderer (diagnostics).
size_t textureCacheEntries(SDL_Renderer* renderer);
void storeWindowClip(SDL_Renderer* renderer, bool active, const IntRect& rect);
void restoreWindowClip(SDL_Renderer* renderer);
void drawVertices(SDL_Renderer* renderer, const Vertex* vertices, size_t count,
                  PrimitiveType type, const Transform& transform, const Texture* texture,
                  SDL_Rect* clip = nullptr);
void applyColor(SDL_Renderer* renderer, const Color& color);
SDL_BlendMode toSdlBlend(const BlendMode& mode);
void applyViewToRenderer(SDL_Renderer* renderer, const View& view, const Vector2u& targetSize);

// The view's logical->device transform for the given renderer. Drawing code
// passes its (logical) rects/points through applyXform before calling SDL.
// Edges are snapped like GL's center-sampling rasterizer did under SDL3
// (round half up), so scaled output matches the original build pixel for
// pixel; SDL itself always renders with scale 1.
struct ViewXform {
	bool identity = true;
	float offX = 0, offY = 0, sx = 1, sy = 1;
};
SDL_FRect applyXform(SDL_Renderer* renderer, SDL_FRect rect);
float applyXformX(SDL_Renderer* renderer, float x);
float applyXformY(SDL_Renderer* renderer, float y);
// Snaps an already-device-space edge the same way applyXform does (for
// scissor rects derived from mapCoordsToPixel).
float snapDeviceEdge(float deviceEdge);

// Draws a texture region through a stencil mask, replicating the game's old
// mask.frag shader: the source pixels are kept where the mask (sampled
// normalized across the destination quad, like the GLSL version did) is pure
// black, and clipped to transparent everywhere else. Used for terrain trim
// and walkway stencils.
void blit_masked(RenderTarget& target, const Texture& src, const IntRect& srcRect,
	const Texture& mask, const Vector2f& destPos, const Vector2f& destSize,
	const Color& tint);
}

// ---------------------------------------------------------------- RenderTarget

class RenderTarget {
public:
	virtual ~RenderTarget() = default;

	virtual Vector2u getSize() const = 0;
	/// Real backing-store size in pixels. Identical to getSize() for render
	/// textures and for windows that are not HiDPI. All drawing is expressed in
	/// logical units (getSize()), and this is what the renderer maps them onto.
	virtual Vector2u getDeviceSize() const { return getSize(); }
	/// Pixels per logical unit. 1.0 everywhere except a HiDPI window, where the
	/// window's backing store is denser than its logical size.
	virtual float getPixelRatio() const { return 1.0f; }
	virtual bool setActive(bool active = true) = 0;
	virtual SDL_Renderer* getRenderer() const = 0;
	virtual void setScissor(const IntRect& rect) = 0;
	virtual void clearScissor() = 0;
	virtual void clear(const Color& color = Color::Black) = 0;
	/// Put the frame on screen. Meaningful for windows; render textures present
	/// by updating their own surface.
	virtual void display() = 0;
	virtual void draw(const Drawable& drawable, const RenderStates& states = RenderStates::Default) = 0;
	virtual void draw(const Vertex* vertices, size_t vertexCount, PrimitiveType type,
	                  const RenderStates& states = RenderStates::Default) = 0;
	void draw(const VertexArray& vertices, const RenderStates& states = RenderStates::Default) {
		draw(vertices.getVertices().data(), vertices.getVertices().size(), vertices.getPrimitiveType(), states);
	}

	virtual void setView(const View& view) { currentView = view; }
	const View& getView() const { return currentView; }
	const View& getDefaultView() const { return defaultView; }

	Vector2f mapPixelToCoords(const Vector2i& point, const View& view) const;
	Vector2f mapPixelToCoords(const Vector2i& point) const { return mapPixelToCoords(point, currentView); }
	Vector2i mapCoordsToPixel(const Vector2f& point, const View& view) const;
	Vector2i mapCoordsToPixel(const Vector2f& point) const { return mapCoordsToPixel(point, currentView); }

	// Per-target scissor state. SDL keeps one clip rect per renderer, but the
	// game switches between the window and several render textures on the same
	// renderer, so each target must remember its own clip and have it
	// re-applied when the target becomes active again.
	bool scissorActive = false;
	IntRect scissorValue{0, 0, 0, 0};
	void applyStoredScissor(SDL_Renderer* renderer) {
		if(!renderer) return;
		if(scissorActive) {
			// The stored rect is in logical units; SDL clips in device pixels.
			float ratio = getPixelRatio();
			SDL_Rect r{
				static_cast<int>(scissorValue.left * ratio),
				static_cast<int>(scissorValue.top * ratio),
				static_cast<int>(scissorValue.width * ratio),
				static_cast<int>(scissorValue.height * ratio),
			};
			SDL_SetRenderClipRect(renderer, &r);
		} else {
			SDL_SetRenderClipRect(renderer, nullptr);
		}
	}

protected:
	View currentView;
	View defaultView;
};

// ---------------------------------------------------------------- Texture

class Image;

class Texture {
public:
	Texture();
	explicit Texture(const Image& image);
	// Copies alias the same surface and GPU cache; the copy re-registers the
	// shared cache so it stays purgeable when renderers come and go.
	Texture(const Texture& other);
	Texture& operator=(const Texture& other);
	~Texture();

	bool loadFromFile(const std::string& filename);
	bool loadFromImage(const Image& image);
	bool create(unsigned width, unsigned height);
	bool update(const Image& image);
	bool update(const Uint8* pixels);
	bool update(const Uint8* pixels, unsigned width, unsigned height, unsigned x, unsigned y);
	Vector2u getSize() const;
	void setSmooth(bool smooth) { smoothFlag = smooth; }
	bool isSmooth() const { return smoothFlag; }
	void setRepeated(bool repeated) { repeatedFlag = repeated; }
	bool isRepeated() const { return repeatedFlag; }
	Image copyToImage() const;

	SDL_Texture* getNativeTexture(SDL_Renderer* renderer) const;
	SDL_Surface* getSurface() const { return surface.get(); }
	void setSurface(SDL_Surface* newSurface);

private:
	std::shared_ptr<SDL_Surface> surface;
	mutable std::shared_ptr<std::map<SDL_Renderer*, SDL_Texture*>> gpuTextures;
	bool smoothFlag = false;
	bool repeatedFlag = false;

	friend class RenderTexture;
	void invalidateGpu();
};

// ---------------------------------------------------------------- Image

class Image {
public:
	Image();
	~Image();

	bool loadFromFile(const std::string& filename);
	bool loadFromStream(InputStream& stream);
	bool saveToFile(const std::string& filename) const;
	bool create(unsigned width, unsigned height, const Color& color = Color::Black);
	bool create(unsigned width, unsigned height, const Uint8* pixels);
	Vector2u getSize() const;
	void createMaskFromColor(const Color& color, Uint8 alpha = 0);
	void copy(const Image& source, unsigned destX, unsigned destY, const IntRect& sourceRect = IntRect(), bool applyAlpha = false);
	Color getPixel(unsigned x, unsigned y) const;
	void setPixel(unsigned x, unsigned y, const Color& color);
	const Uint8* getPixelsPtr() const;

	SDL_Surface* getSurface() const { return surface.get(); }
	void setSurface(SDL_Surface* newSurface) { surface.reset(newSurface); }

private:
	std::shared_ptr<SDL_Surface> surface;
	friend class Texture;
};

// ---------------------------------------------------------------- Font

class Font {
public:
	struct Glyph {
		int advance = 0;
		FloatRect bounds;
		IntRect textureRect;
		const Texture* texture = nullptr;
	};
	struct Info {
		std::string family;
	};

	Font();
	~Font();

	bool loadFromFile(const std::string& filename);
	const Info& getInfo() const { return info; }
	const Glyph& getGlyph(Uint32 code, unsigned characterSize, bool bold) const;
	float getKerning(Uint32 first, Uint32 second, unsigned characterSize) const;
	float getLineSpacing(unsigned characterSize) const;
	float getUnderlinePosition(unsigned characterSize) const;
	float getUnderlineThickness(unsigned characterSize) const;
	const Texture& getTexture(unsigned characterSize) const;

	TTF_Font* getTtfFont(unsigned characterSize, bool bold = false, bool italic = false, bool underline = false) const;
	SDL_Renderer* rendererForText() const;

private:
	Info info;
	std::string filename;
	mutable std::map<unsigned, TTF_Font*> fonts;
	mutable std::map<Uint32, Glyph> glyphCache;
	mutable Texture dummyTexture;
};

// ---------------------------------------------------------------- Text

class Text : public Drawable {
public:
	enum Style { Regular = 0, Bold = 1, Italic = 2, Underlined = 4 };

	Text();
	Text(const String& string, const Font& font, unsigned characterSize = 30);

	void setString(const String& string);
	void setString(const std::string& string);
	void setString(const char* string);
	const String& getString() const { return string; }

	void setFont(const Font& font);
	const Font* getFont() const { return font; }

	void setCharacterSize(unsigned size);
	unsigned getCharacterSize() const { return characterSize; }
	void setLineSpacing(float spacing) { lineSpacing = spacing; }
	float getLineSpacing() const { return lineSpacing; }

	void setStyle(Uint32 style) { textStyle = style; }
	Uint32 getStyle() const { return textStyle; }

	void setFillColor(const Color& color) { fillColor = color; }
	const Color& getFillColor() const { return fillColor; }
	void setOutlineColor(const Color& color) { outlineColor = color; }
	const Color& getOutlineColor() const { return outlineColor; }
	void setOutlineThickness(float thickness) { outlineThickness = thickness; }
	float getOutlineThickness() const { return outlineThickness; }

	void setPosition(float x, float y) { position = {x, y}; }
	void setPosition(const Vector2f& pos) { position = pos; }
	const Vector2f& getPosition() const { return position; }
	void move(float dx, float dy) { position.x += dx; position.y += dy; }
	void setScale(float x, float y) { scale = {x, y}; }
	void setScale(const Vector2f& s) { scale = s; }
	const Vector2f& getScale() const { return scale; }
	void setOrigin(float x, float y) { origin = {x, y}; }
	void setOrigin(const Vector2f& o) { origin = o; }
	const Vector2f& getOrigin() const { return origin; }

	FloatRect getLocalBounds() const;
	FloatRect getGlobalBounds() const;
	Vector2f findCharacterPos(std::size_t index) const;

	void draw(RenderTarget& target, const RenderStates& states = RenderStates::Default) const override;

private:
	String string;
	const Font* font = nullptr;
	unsigned characterSize = 30;
	float lineSpacing = 1.0f;
	Uint32 textStyle = Regular;
	Color fillColor = Color::White;
	Color outlineColor = Color::Black;
	float outlineThickness = 0;
	Vector2f position;
	Vector2f scale{1, 1};
	Vector2f origin;
};

// ---------------------------------------------------------------- Shape

class Shape : public Drawable {
public:
	virtual ~Shape() = default;

	void setPosition(float x, float y) { position = {x, y}; }
	void setPosition(const Vector2f& pos) { position = pos; }
	const Vector2f& getPosition() const { return position; }
	void move(float dx, float dy) { position.x += dx; position.y += dy; }

	void setFillColor(const Color& color) { fillColor = color; }
	const Color& getFillColor() const { return fillColor; }
	void setOutlineColor(const Color& color) { outlineColor = color; }
	const Color& getOutlineColor() const { return outlineColor; }
	void setOutlineThickness(float thickness) { outlineThickness = thickness; }
	float getOutlineThickness() const { return outlineThickness; }

	FloatRect getGlobalBounds() const;
	void update() {}
	void setTexture(const Texture* tex) { texture = tex; }
	void setTextureRect(const IntRect& rect) { textureRect = rect; }
	virtual size_t getPointCount() const = 0;
	virtual Vector2f getPoint(size_t index) const = 0;

	void draw(RenderTarget& target, const RenderStates& states = RenderStates::Default) const override;

protected:
	Vector2f position;
	Color fillColor = Color::White;
	Color outlineColor = Color::Black;
	float outlineThickness = 0;
	const Texture* texture = nullptr;
	IntRect textureRect;
};

class RectangleShape : public Shape {
public:
	explicit RectangleShape(const Vector2f& size = Vector2f{});
	void setSize(const Vector2f& size) { this->size = size; }
	const Vector2f& getSize() const { return size; }
	size_t getPointCount() const override { return 4; }
	Vector2f getPoint(size_t index) const override;
private:
	Vector2f size;
};

class CircleShape : public Shape {
public:
	explicit CircleShape(float radius = 0, size_t pointCount = 30);
	void setRadius(float r) { radius = r; }
	float getRadius() const { return radius; }
	void setPointCount(size_t count) { pointCount = count; }
	size_t getPointCount() const override { return pointCount; }
	Vector2f getPoint(size_t index) const override;
private:
	float radius;
	size_t pointCount;
};

class ConvexShape : public Shape {
public:
	explicit ConvexShape(size_t pointCount = 0);
	void setPointCount(size_t count) { points.resize(count); }
	size_t getPointCount() const override { return points.size(); }
	void setPoint(size_t index, const Vector2f& point) { points[index] = point; }
	Vector2f getPoint(size_t index) const override { return points[index]; }
private:
	std::vector<Vector2f> points;
};

// ---------------------------------------------------------------- Sprite

class Sprite : public Drawable {
public:
	Sprite();
	explicit Sprite(const Texture& texture);
	Sprite(const Texture& texture, const IntRect& rectangle);

	void setTexture(const Texture& texture, bool resetRect = false);
	const Texture* getTexture() const { return texture; }
	void setTextureRect(const IntRect& rectangle) { textureRect = rectangle; }
	const IntRect& getTextureRect() const { return textureRect; }
	void setColor(const Color& color) { this->color = color; }
	const Color& getColor() const { return color; }
	void setPosition(float x, float y) { position = {x, y}; }
	void setPosition(const Vector2f& pos) { position = pos; }
	const Vector2f& getPosition() const { return position; }
	void move(float dx, float dy) { position.x += dx; position.y += dy; }
	void setScale(float x, float y) { scale = {x, y}; }
	void setScale(const Vector2f& s) { scale = s; }
	const Vector2f& getScale() const { return scale; }
	void setOrigin(float x, float y) { origin = {x, y}; }
	void setOrigin(const Vector2f& o) { origin = o; }
	const Vector2f& getOrigin() const { return origin; }

	FloatRect getLocalBounds() const;
	FloatRect getGlobalBounds() const;
	Vector2f findCharacterPos(std::size_t index) const;

	void draw(RenderTarget& target, const RenderStates& states = RenderStates::Default) const override;

private:
	const Texture* texture = nullptr;
	IntRect textureRect;
	Color color = Color::White;
	Vector2f position;
	Vector2f scale{1, 1};
	Vector2f origin;
};

// ---------------------------------------------------------------- RenderTexture

class RenderTexture : public RenderTarget {
public:
	RenderTexture();
	~RenderTexture();

	bool create(unsigned width, unsigned height);
	bool setActive(bool active = true) override;
	void display() override;
	const Texture& getTexture() const;
	Vector2u getSize() const override { return size; }
	void clear(const Color& color = Color::Black) override;
	void draw(const Drawable& drawable, const RenderStates& states = RenderStates::Default) override;
	void draw(const Vertex* vertices, size_t vertexCount, PrimitiveType type,
	          const RenderStates& states = RenderStates::Default) override;

	SDL_Renderer* getRenderer() const override { return renderer; }
	void setScissor(const IntRect& rect) override;
	void clearScissor() override;
	void setSmooth(bool smooth) { texture.setSmooth(smooth); }
	void setRepeated(bool repeated) { texture.setRepeated(repeated); }
	/// Builds this render texture's mirror surface by blitting the given
	/// region of a source texture on the CPU. This replaces the old
	/// render-then-read-back mirroring, which is unreliable on some GPU
	/// backends and poisoned tessels with black or stale content.
	void mirrorFrom(const Texture& src, const IntRect& srcRect);
	void setView(const View& view) override { currentView = view; if(active) priv::applyViewToRenderer(renderer, currentView, size); }

private:
	SDL_Renderer* renderer = nullptr;
	SDL_Renderer* createdWith = nullptr;
	Uint64 targetGeneration = 0;
	SDL_Texture* target = nullptr;
	mutable Texture texture;
	mutable bool dirty = false;
	Vector2u size{0, 0};
	bool active = false;

	// Bring the texture mirror up to date with everything drawn since the last
	// display(). SDL3 render textures expose live content through getTexture()
	// even before display(); game code relies on that (e.g. trim masks are
	// built by drawing into a render texture and immediately copying it).
	void syncTexture() const;

	// Re-resolve the main renderer. The main window can be recreated at
	// runtime (display mode / UI scale changes), which destroys the renderer
	// all render textures were created on; in that case the offscreen target
	// must be recreated as well. Its contents are transient, so nothing needs
	// to be preserved across the swap.
	bool ensureTarget() {
		SDL_Renderer* main = priv::mainRenderer();
		if(!main) { renderer = nullptr; createdWith = nullptr; targetGeneration = 0; return false; }
		if(renderer == main && target && targetGeneration == priv::rendererGeneration(main)) return true;
		if(target) {
			// Only destroy the old target if its renderer is still alive and
			// is still the one at that address; otherwise SDL already freed
			// it along with the renderer.
			if(createdWith && targetGeneration && targetGeneration == priv::rendererGeneration(createdWith))
				SDL_DestroyTexture(target);
			target = nullptr;
		}
		targetGeneration = 0;
		renderer = main;
		createdWith = main;
		if(size.x == 0 || size.y == 0) return false;
		target = SDL_CreateTexture(main, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, static_cast<int>(size.x), static_cast<int>(size.y));
		if(!target) return false;
		targetGeneration = priv::rendererGeneration(main);
		SDL_SetRenderTarget(main, target);
		SDL_SetTextureBlendMode(target, SDL_BLENDMODE_BLEND);
		SDL_SetRenderDrawColor(main, 0, 0, 0, 255);
		SDL_RenderClear(main);
		texture.invalidateGpu();
		return true;
	}
};

// ---------------------------------------------------------------- Window / events

using WindowHandle = void*;

struct VideoMode {
	unsigned width = 0;
	unsigned height = 0;
	unsigned bitsPerPixel = 32;
	VideoMode() = default;
	VideoMode(unsigned width, unsigned height, unsigned bitsPerPixel = 32)
		: width(width), height(height), bitsPerPixel(bitsPerPixel) {}
	bool isValid() const;
	static VideoMode getDesktopMode();
};

namespace Style {
	enum { None = 0, Titlebar = 1 << 0, Resize = 1 << 1, Close = 1 << 2, Fullscreen = 1 << 3, Hidden = 1 << 4, Default = Titlebar | Resize | Close };
}

struct ContextSettings {
	unsigned depthBits = 0;
	unsigned stencilBits = 0;
	unsigned antialiasingLevel = 0;
	unsigned majorVersion = 4;
	unsigned minorVersion = 1;
	bool sRgbCapable = false;
	unsigned attributeFlags = 0;
};

class Keyboard {
public:
	enum Key {
		Unknown = -1, A = 0, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
		Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,
		Escape, LControl, LShift, LAlt, LSystem, RControl, RShift, RAlt, RSystem, Menu,
		LBracket, RBracket, Semicolon, Comma, Period, Apostrophe, Slash, Backslash, Grave, Equal, Hyphen,
		Space, Enter, Backspace, Tab, PageUp, PageDown, End, Home, Insert, Delete,
		Add, Subtract, Multiply, Divide, Left, Right, Up, Down,
		Numpad0, Numpad1, Numpad2, Numpad3, Numpad4, Numpad5, Numpad6, Numpad7, Numpad8, Numpad9,
		F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12, F13, F14, F15,
		Pause, KeyCount,
		Tilde = Grave, Dash = Hyphen, BackSpace = Backspace, BackSlash = Backslash,
		SemiColon = Semicolon, Return = Enter, Quote = Apostrophe
	};
	enum Scancode { ScancodeUnknown = -1 };
	static bool isKeyPressed(Key key);
};

namespace priv {
// Translates an SDL keycode into the compat layer's key enum. Exposed so the
// mapping (especially F-keys, numpad and arrows) can be regression-tested.
Keyboard::Key keyFromSdl(SDL_Keycode key);
// Discards queued input (keyboard/mouse/text) for every window except `keep`.
// Focus and lifecycle events are preserved. Used while a modal dialog owns
// input so the game/minimap cannot process stale clicks after it closes.
void discardInputEventsExcept(SDL_Window* keep);
// Discards queued input for every window.
void discardAllInputEvents();
// Debug/test capture hook (see test/visual_ab.sh). Requests that the next present
// of every window be written into $BOE_SHOT_DIR, tagged with `tag`. Inert unless
// BOE_SHOT_DIR is set, so it costs nothing in a normal run.
void request_frame_capture(const std::string& tag);
// Modal stack. While non-empty, keyboard and text input are delivered to the
// top modal window regardless of which window SDL reports as focused.
void pushModal(SDL_Window* window);
void popModal(SDL_Window* window);
SDL_Window* topModal();
}

class Mouse {
public:
	enum Button { Left, Right, Middle, XButton1, XButton2, ButtonCount };
	enum Wheel { VerticalWheel, HorizontalWheel };
	static Vector2i getPosition();
	static Vector2i getPosition(const Window& relativeTo);
	static void setPosition(const Vector2i& position);
	static void setPosition(const Vector2i& position, const Window& relativeTo);
};

class Window;

class Event {
public:
	struct SizeEvent { unsigned width; unsigned height; };
	struct KeyEvent { Keyboard::Key code; bool alt; bool control; bool shift; bool system; };
	struct TextEvent { Uint32 unicode; };
	struct MouseMoveEvent { int x; int y; };
	struct MouseButtonEvent { Mouse::Button button; int x; int y; };
	struct MouseWheelEvent { int delta; int x; int y; };
	struct MouseWheelScrollEvent { Mouse::Wheel wheel; float delta; int x; int y; };
	struct JoystickConnectEvent { unsigned joystickId; };
	struct JoystickMoveEvent { unsigned joystickId; int axis; float position; };
	struct JoystickButtonEvent { unsigned joystickId; unsigned button; };
	struct TouchEvent { unsigned finger; int x; int y; };
	struct SensorEvent { int type; float x; float y; float z; };

	enum EventType {
		Closed, Resized, LostFocus, GainedFocus, TextEntered, KeyPressed, KeyReleased,
		MouseWheelMoved, MouseWheelScrolled, MouseButtonPressed, MouseButtonReleased,
		MouseMoved, MouseEntered, MouseLeft, JoystickButtonPressed, JoystickButtonReleased,
		JoystickMoved, JoystickConnected, JoystickDisconnected, TouchBegan, TouchMoved,
		TouchEnded, SensorChanged, Count
	};

	EventType type = Closed;
	union {
		SizeEvent size;
		KeyEvent key;
		TextEvent text;
		MouseMoveEvent mouseMove;
		MouseButtonEvent mouseButton;
		MouseWheelEvent mouseWheel;
		MouseWheelScrollEvent mouseWheelScroll;
		JoystickConnectEvent joystickConnect;
		JoystickMoveEvent joystickMove;
		JoystickButtonEvent joystickButton;
		TouchEvent touch;
		SensorEvent sensor;
	};
};

class Window {
public:
	Window();
	Window(VideoMode mode, const String& title, Uint32 style = Style::Default, const ContextSettings& settings = ContextSettings());
	explicit Window(WindowHandle handle);
	virtual ~Window();

	void create(VideoMode mode, const String& title, Uint32 style = Style::Default, const ContextSettings& settings = ContextSettings());
	void close();
	bool isOpen() const { return window != nullptr; }

	bool pollEvent(Event& event);
	bool waitEvent(Event& event);

	void setActive(bool active = true);
	void setVisible(bool visible);
	void setPosition(const Vector2i& position);
	Vector2i getPosition() const;
	void setTitle(const String& title);
	void setIcon(unsigned width, unsigned height, const Uint8* pixels);
	// Text input (SDL3 enables character events per window).
	void startTextInput() { if(window) SDL_StartTextInput(window); }
	void stopTextInput() { if(window) SDL_StopTextInput(window); }
	void setFramerateLimit(unsigned limit);
	void setVerticalSyncEnabled(bool enabled);
	void setKeyRepeatEnabled(bool enabled);
	void setMouseCursorVisible(bool visible);
	WindowHandle getSystemHandle() const;
	Vector2u getSize() const;
	void setMinimumSize(int width, int height) { if(window) SDL_SetWindowMinimumSize(window, width, height); }
	void display();

	SDL_Window* getSdlWindow() const { return window; }
	SDL_Renderer* getSdlRenderer() const { return renderer; }

protected:
	SDL_Window* window = nullptr;
	SDL_Renderer* renderer = nullptr;
	Vector2i windowPosition;
	unsigned frameLimit = 0;
	bool ownsRenderer = true;
};

class RenderWindow : public Window, public RenderTarget {
public:
	RenderWindow();
	RenderWindow(VideoMode mode, const String& title, Uint32 style = Style::Default, const ContextSettings& settings = ContextSettings());
	explicit RenderWindow(WindowHandle handle);
	~RenderWindow() override;

	void create(VideoMode mode, const String& title, Uint32 style = Style::Default, const ContextSettings& settings = ContextSettings()) {
		Window::create(mode, title, style, settings);
		refreshDefaultView();
	}
	bool setActive(bool active = true) override;
	Vector2u getSize() const override { return Window::getSize(); }
	Vector2u getDeviceSize() const override;
	float getPixelRatio() const override;
	void clear(const Color& color = Color::Black) override;
	void draw(const Drawable& drawable, const RenderStates& states = RenderStates::Default) override;
	void draw(const Vertex* vertices, size_t vertexCount, PrimitiveType type,
	          const RenderStates& states = RenderStates::Default) override;
	void display() override { Window::display(); }
	void setView(const View& view) override { currentView = view; if(std::getenv("BOE_DEBUG_RENDER")) std::fprintf(stderr, "WINDOW view %gx%g vp=%g,%g,%g,%g\n", view.getSize().x, view.getSize().y, view.getViewport().left, view.getViewport().top, view.getViewport().width, view.getViewport().height); applyView(); }
	void refreshDefaultView();

	// Internal helpers used by the compat drawing code.
	void applyView();
	/// A view whose units are device pixels (1:1 with the backing store). Use it
	/// when drawing something that is already expressed in pixels - a captured
	/// background, a 1:1 blit - so HiDPI does not scale it a second time.
	View getDeviceView() const;
	SDL_Renderer* getRenderer() const override { return renderer; }
	void setScissor(const IntRect& rect) override;
	void clearScissor() override;
	Vector2u targetSize() const { return Window::getSize(); }
};


} // namespace ui

#endif
