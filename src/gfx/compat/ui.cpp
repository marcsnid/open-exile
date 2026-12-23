#include "gfx/compat/ui.hpp"

#include <SDL3/SDL_system.h>

#include "gfx/imgui_layer.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <set>

namespace ui {

// Defined near Texture::getNativeTexture; used by the masked-composite cache too.
SDL_ScaleMode artScaleMode();

const BlendMode BlendMode::BlendNone(BlendMode::Zero, BlendMode::One, BlendMode::Add, BlendMode::Zero, BlendMode::One, BlendMode::Add);
const BlendMode BlendMode::BlendAlpha(BlendMode::SrcAlpha, BlendMode::OneMinusSrcAlpha, BlendMode::Add, BlendMode::One, BlendMode::OneMinusSrcAlpha, BlendMode::Add);
const BlendMode BlendMode::BlendAdd(BlendMode::SrcAlpha, BlendMode::One, BlendMode::Add, BlendMode::One, BlendMode::One, BlendMode::Add);
const BlendMode BlendMode::BlendMultiply(BlendMode::DstColor, BlendMode::Zero, BlendMode::Add, BlendMode::DstAlpha, BlendMode::Zero, BlendMode::Add);

const Color Color::Black(0, 0, 0);
const Color Color::White(255, 255, 255);
const Color Color::Red(255, 0, 0);
const Color Color::Green(0, 255, 0);
const Color Color::Blue(0, 0, 255);
const Color Color::Yellow(255, 255, 0);
const Color Color::Magenta(255, 0, 255);
const Color Color::Cyan(0, 255, 255);
const Color Color::Transparent(0, 0, 0, 0);

static std::string utf8Str(const String& s) {
	auto u = s.toUtf8();
	return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

namespace priv {
static SDL_Renderer* gMainRenderer = nullptr;
SDL_Renderer* mainRenderer() { return gMainRenderer; }
void setMainRenderer(SDL_Renderer* renderer) { gMainRenderer = renderer; }

// Registry of live renderers. Render textures draw on the main renderer, but
// the main window can be recreated (e.g. when the display mode or UI scale is
// changed in preferences). When that happens the old renderer is destroyed and
// every cached pointer/texture associated with it becomes dangling, so we
// track liveness to avoid destroying SDL objects on dead renderers.
// NOTE: deliberately leaked (never destroyed) so that shutdown-time texture
// cleanup can still query renderer liveness regardless of static destruction
// order across translation units.
static std::set<SDL_Renderer*>& liveRenderers() {
	static std::set<SDL_Renderer*>* s = new std::set<SDL_Renderer*>();
	return *s;
}
// Monotonic per-renderer id. Unlike the raw pointer, this can never collide
// when the allocator reuses an address for a new renderer.
static std::map<SDL_Renderer*, Uint64>& rendererGenerations() {
	static std::map<SDL_Renderer*, Uint64>* m = new std::map<SDL_Renderer*, Uint64>();
	return *m;
}
static Uint64& nextRendererGeneration() {
	static Uint64 next = 0;
	return next;
}
void registerRenderer(SDL_Renderer* r) {
	if(!r) return;
	liveRenderers().insert(r);
	rendererGenerations()[r] = ++nextRendererGeneration();
}
void unregisterRenderer(SDL_Renderer* r); // defined below, once the caches exist
bool isRendererAlive(SDL_Renderer* r) { return r && liveRenderers().count(r) > 0; }
Uint64 rendererGeneration(SDL_Renderer* r) {
	if(!r) return 0;
	auto it = rendererGenerations().find(r);
	return it == rendererGenerations().end() ? 0 : it->second;
}

// Registry of every live Texture's per-renderer GPU cache.
//
// Textures routinely outlive the renderers they are drawn on: UI graphics
// (buttons, tile tessels, ...) are global, while every dialog creates and
// destroys its own renderer. SDL frees all textures created on a renderer when
// the renderer dies, but these caches are keyed by the raw SDL_Renderer*
// pointer, and the allocator happily hands a freshly created renderer the same
// address. Without purging, a new renderer would be served textures that were
// already destroyed, which shows up as dialogs randomly drawing black, white,
// or with stale pixels tiled across them.
//
// The registry holds weak pointers so a Texture disappearing deregisters itself
// implicitly; a Texture's map is shared between copies, so the map pointer is
// the identity.
using GpuTextureCache = std::map<SDL_Renderer*, SDL_Texture*>;
static std::vector<std::weak_ptr<GpuTextureCache>>& gpuTextureCaches() {
	static std::vector<std::weak_ptr<GpuTextureCache>>* v = new std::vector<std::weak_ptr<GpuTextureCache>>();
	return *v;
}
void registerTextureCache(const std::shared_ptr<GpuTextureCache>& cache) {
	if(!cache) return;
	auto& caches = gpuTextureCaches();
	for(auto it = caches.begin(); it != caches.end();) {
		auto existing = it->lock();
		if(!existing) { it = caches.erase(it); continue; }
		if(existing.get() == cache.get()) return; // already registered
		++it;
	}
	caches.push_back(cache);
}
// Diagnostics/tests: how many textures are cached for this renderer. Should be
// zero once the renderer has been unregistered.
size_t textureCacheEntries(SDL_Renderer* r) {
	size_t count = 0;
	for(auto& weak : gpuTextureCaches()) {
		auto cache = weak.lock();
		if(cache) count += cache->count(r);
	}
	return count;
}
// Defined next to the mask cache further down.
void purgeMaskedCacheFor(SDL_Renderer* r);

// The window's clip rect, remembered per renderer so that render textures can
// temporarily take over the renderer's clip state and restore the window's
// when they are done. Each window has its own renderer, so this is keyed by
// renderer and effectively holds the "current window" clip.
struct ClipState { bool active = false; IntRect rect{0, 0, 0, 0}; };
static std::map<SDL_Renderer*, ClipState>& windowClips() {
	static std::map<SDL_Renderer*, ClipState>* m = new std::map<SDL_Renderer*, ClipState>();
	return *m;
}
void storeWindowClip(SDL_Renderer* r, bool active, const IntRect& rect) {
	if(!r) return;
	auto& s = windowClips()[r];
	s.active = active;
	s.rect = rect;
}
void restoreWindowClip(SDL_Renderer* r) {
	if(!r) return;
	auto it = windowClips().find(r);
	if(it != windowClips().end() && it->second.active) {
		SDL_Rect cr{it->second.rect.left, it->second.rect.top, it->second.rect.width, it->second.rect.height};
		SDL_SetRenderClipRect(r, &cr);
	} else {
		SDL_SetRenderClipRect(r, nullptr);
	}
}

static SDL_FColor fcolor(const Color& c) {
	return SDL_FColor{c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f};
}

SDL_BlendMode toSdlBlend(const BlendMode& mode) {
	if(mode == BlendMode::BlendNone) return SDL_BLENDMODE_NONE;
	if(mode == BlendMode::BlendAdd) return SDL_BLENDMODE_ADD;
	if(mode == BlendMode::BlendMultiply) return SDL_BLENDMODE_MUL;
	return SDL_BLENDMODE_BLEND;
}

void applyColor(SDL_Renderer* renderer, const Color& color) {
	SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
}

// Per-renderer view transform. This performs the view's logical->device
// scaling here (with GL-compatible edge snapping) instead of letting SDL do
// it, because SDL's rasterizer includes partially covered boundary pixels
// while GL/SDL3 excluded them, which shifted all scaled output by one pixel.
static std::map<SDL_Renderer*, ViewXform>& viewXforms() {
	static std::map<SDL_Renderer*, ViewXform>* m = new std::map<SDL_Renderer*, ViewXform>();
	return *m;
}

void unregisterRenderer(SDL_Renderer* r) {
	if(!r) return;
	liveRenderers().erase(r);
	// Drop every cache entry belonging to the dying renderer while the
	// renderer (and therefore the textures) still exist. SDL frees all
	// textures created on a renderer when it is destroyed, and a later
	// renderer can reuse the same pointer, so keeping stale entries around
	// would hand out dead handles.
	size_t purged = 0;
	for(auto& weak : gpuTextureCaches()) {
		auto cache = weak.lock();
		if(!cache) continue;
		auto it = cache->find(r);
		if(it != cache->end()) {
			if(it->second) SDL_DestroyTexture(it->second);
			cache->erase(it);
			++purged;
		}
	}
	if(std::getenv("BOE_DEBUG_RENDER"))
		std::fprintf(stderr, "RENDERER destroy %p (generation %llu): purged %zu cached textures\n",
			static_cast<void*>(r), static_cast<unsigned long long>(rendererGeneration(r)), purged);
	// Per-renderer auxiliary state. A stale view transform or clip rect at a
	// reused address would shift/clip the next renderer's output.
	windowClips().erase(r);
	viewXforms().erase(r);
	purgeMaskedCacheFor(r);
	rendererGenerations().erase(r);
}

static float snapEdge(float deviceEdge) {
	// GL center-sampling: a row/column whose center lies exactly on the edge
	// is not covered, which works out to rounding the edge half up.
	return std::floor(deviceEdge + 0.5f);
}

float snapDeviceEdge(float deviceEdge) { return snapEdge(deviceEdge); }

SDL_FRect applyXform(SDL_Renderer* renderer, SDL_FRect rect) {
	auto it = viewXforms().find(renderer);
	if(it == viewXforms().end() || it->second.identity) return rect;
	auto& x = it->second;
	SDL_FRect out;
	out.x = snapEdge(rect.x * x.sx + x.offX);
	out.y = snapEdge(rect.y * x.sy + x.offY);
	out.w = std::max(1.0f, snapEdge((rect.x + rect.w) * x.sx + x.offX) - out.x);
	out.h = std::max(1.0f, snapEdge((rect.y + rect.h) * x.sy + x.offY) - out.y);
	return out;
}

float applyXformX(SDL_Renderer* renderer, float coord) {
	auto it = viewXforms().find(renderer);
	if(it == viewXforms().end() || it->second.identity) return coord;
	auto& x = it->second;
	return snapEdge(coord * x.sx + x.offX);
}

float applyXformY(SDL_Renderer* renderer, float coord) {
	auto it = viewXforms().find(renderer);
	if(it == viewXforms().end() || it->second.identity) return coord;
	auto& x = it->second;
	return snapEdge(coord * x.sy + x.offY);
}

void applyViewToRenderer(SDL_Renderer* renderer, const View& view, const Vector2u& targetSize) {
	FloatRect vp = view.getViewport();
	if(vp.width <= 0 || vp.height <= 0) vp = FloatRect{0, 0, 1, 1};
	// Keep the exact float viewport for the transform; the SDL viewport (which
	// only serves to clip) may truncate to ints.
	float rx = vp.left * targetSize.x, ry = vp.top * targetSize.y;
	float rw = vp.width * targetSize.x, rh = vp.height * targetSize.y;
	SDL_Rect rect{
		static_cast<int>(rx), static_cast<int>(ry),
		static_cast<int>(rw), static_cast<int>(rh),
	};
	SDL_SetRenderViewport(renderer, &rect);
	Vector2f size = view.getSize();
	if(size.x <= 0 || size.y <= 0) size = Vector2f{static_cast<float>(targetSize.x), static_cast<float>(targetSize.y)};
	float sx = rw / size.x, sy = rh / size.y;
	ViewXform& x = viewXforms()[renderer];
	if((std::abs(sx - 1.0f) < 1e-4 && std::abs(sy - 1.0f) < 1e-4)
	   || sx <= 0 || sy <= 0) {
		x = ViewXform{}; // identity
	} else {
		// The SDL viewport already shifts the drawing origin to the viewport's
		// top-left; the xform only carries the px-per-view-unit scale. Adding
		// the viewport origin here as well applied it twice (the centred
		// design view drew everything a full canvas-origin to the right).
		x.identity = false;
		x.offX = 0;
		x.offY = 0;
		x.sx = sx;
		x.sy = sy;
	}
	// Scaling is applied by applyXform, not by SDL.
	SDL_SetRenderScale(renderer, 1.0f, 1.0f);
}

// ---------------------------------------------------------------- masking

// Cache of masked composites, keyed by a hash of the participating pixels.
// Trim masks are tiny (28x36) but requested for every terrain tile every
// frame, so the combined result is cached per (source region, mask) pair.
struct MaskedCache {
	std::map<std::pair<SDL_Renderer*, Uint64>, SDL_Texture*> entries;
	~MaskedCache() {
		for(auto& p : entries) if(p.second && isRendererAlive(p.first.first)) SDL_DestroyTexture(p.second);
	}
};
static MaskedCache& maskedCache() {
	static MaskedCache* cache = new MaskedCache();
	return *cache;
}

void purgeMaskedCacheFor(SDL_Renderer* r) {
	auto& entries = maskedCache().entries;
	for(auto it = entries.begin(); it != entries.end();) {
		if(it->first.first == r) {
			if(it->second) SDL_DestroyTexture(it->second);
			it = entries.erase(it);
		} else {
			++it;
		}
	}
}

static Uint64 fnv1a(const Uint8* data, size_t len, Uint64 h = 14695981039346656037ULL) {
	for(size_t i = 0; i < len; ++i) {
		h ^= data[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static bool extractRegion(SDL_Surface* surface, const IntRect& rect, std::vector<Uint8>& out) {
	if(!surface || rect.width <= 0 || rect.height <= 0) return false;
	SDL_Surface* conv = SDL_ConvertSurface(surface, SDL_PIXELFORMAT_RGBA32);
	if(!conv) return false;
	out.resize(static_cast<size_t>(rect.width) * rect.height * 4);
	const int srcW = conv->w;
	for(int y = 0; y < rect.height; ++y) {
		int sy = rect.top + y;
		if(sy < 0 || sy >= conv->h) continue;
		const Uint8* row = static_cast<const Uint8*>(conv->pixels) + static_cast<size_t>(sy) * conv->pitch;
		for(int x = 0; x < rect.width; ++x) {
			int sx = rect.left + x;
			if(sx < 0 || sx >= srcW) continue;
			std::memcpy(out.data() + (static_cast<size_t>(y) * rect.width + x) * 4, row + sx * 4, 4);
		}
	}
	SDL_DestroySurface(conv);
	return true;
}

void blit_masked(RenderTarget& target, const Texture& src, const IntRect& srcRect,
	const Texture& mask, const Vector2f& destPos, const Vector2f& destSize,
	const Color& tint) {
	SDL_Renderer* renderer = target.getRenderer();
	if(!renderer || !src.getSurface() || !mask.getSurface()) return;
	if(srcRect.width <= 0 || srcRect.height <= 0 || destSize.x <= 0 || destSize.y <= 0) return;
	
	std::vector<Uint8> srcPix, maskPix;
	if(!extractRegion(src.getSurface(), srcRect, srcPix)) return;
	Vector2u maskSize = mask.getSize();
	if(maskSize.x == 0 || maskSize.y == 0) return;
	if(!extractRegion(mask.getSurface(), IntRect{0, 0, static_cast<int>(maskSize.x), static_cast<int>(maskSize.y)}, maskPix)) return;
	
	Uint64 h = fnv1a(reinterpret_cast<const Uint8*>(src.getSurface()), sizeof(void*));
	h = fnv1a(reinterpret_cast<const Uint8*>(mask.getSurface()), sizeof(void*), h);
	Sint32 dims[6] = {static_cast<Sint32>(srcRect.left), static_cast<Sint32>(srcRect.top),
		static_cast<Sint32>(srcRect.width), static_cast<Sint32>(srcRect.height),
		static_cast<Sint32>(maskSize.x), static_cast<Sint32>(maskSize.y)};
	h = fnv1a(reinterpret_cast<const Uint8*>(dims), sizeof(dims), h);
	h = fnv1a(srcPix.data(), srcPix.size(), h);
	h = fnv1a(maskPix.data(), maskPix.size(), h);
	
	auto key = std::make_pair(renderer, h);
	auto& cache = maskedCache().entries;
	SDL_Texture* outTex = nullptr;
	auto it = cache.find(key);
	if(it != cache.end()) {
		outTex = it->second;
	} else {
		if(cache.size() > 256) {
			for(auto& p : cache) if(p.second && isRendererAlive(p.first.first)) SDL_DestroyTexture(p.second);
			cache.clear();
		}
		// Combine on the CPU: keep source pixels where the mask (sampled
		// nearest-neighbour across the quad, matching the GLSL shader's
		// gl_TexCoord lookup) is pure black; transparent elsewhere.
		std::vector<Uint8> combined(srcPix.size(), 0);
		int w = srcRect.width, hh = srcRect.height;
		for(int y = 0; y < hh; ++y) {
			int my = static_cast<int>(static_cast<float>(y) / hh * maskSize.y);
			for(int x = 0; x < w; ++x) {
				int mx = static_cast<int>(static_cast<float>(x) / w * maskSize.x);
				const Uint8* mp = maskPix.data() + (static_cast<size_t>(my) * maskSize.x + mx) * 4;
				const Uint8* sp = srcPix.data() + (static_cast<size_t>(y) * w + x) * 4;
				Uint8* op = combined.data() + (static_cast<size_t>(y) * w + x) * 4;
				if(mp[0] == 0 && mp[1] == 0 && mp[2] == 0) {
					op[0] = sp[0]; op[1] = sp[1]; op[2] = sp[2]; op[3] = sp[3];
				}
			}
		}
		SDL_Surface* surf = SDL_CreateSurfaceFrom(static_cast<int>(w), hh, SDL_PIXELFORMAT_RGBA32,
			combined.data(), static_cast<int>(w) * 4);
		if(!surf) return;
		outTex = SDL_CreateTextureFromSurface(renderer, surf);
		SDL_DestroySurface(surf);
		if(!outTex) return;
		SDL_SetTextureBlendMode(outTex, SDL_BLENDMODE_BLEND);
		// Trim-masked terrain art is magnified like everything else; without
		// this it silently used SDL's linear default and looked softer than the
		// unmasked tiles beside it.
		SDL_SetTextureScaleMode(outTex, artScaleMode());
		cache.emplace(key, outTex);
	}
	
	SDL_SetTextureColorMod(outTex, tint.r, tint.g, tint.b);
	SDL_SetTextureAlphaMod(outTex, tint.a);
	SDL_FRect dst = applyXform(renderer, SDL_FRect{destPos.x, destPos.y, destSize.x, destSize.y});
	SDL_RenderTexture(renderer, outTex, nullptr, &dst);
	SDL_SetTextureColorMod(outTex, 255, 255, 255);
	SDL_SetTextureAlphaMod(outTex, 255);
}

void drawVertices(SDL_Renderer* renderer, const Vertex* vertices, size_t count,
	PrimitiveType type, const Transform& transform, const Texture* texture, SDL_Rect*) {
	if(!renderer || !vertices || count == 0) return;
	if(type == Lines || type == LineStrip) {
		for(size_t i = 0; i + 1 < count; ++i) {
			Vector2f a = transform.transformPoint(vertices[i].position);
			Vector2f b = transform.transformPoint(vertices[i + 1].position);
			applyColor(renderer, vertices[i].color);
			SDL_RenderLine(renderer, applyXformX(renderer, a.x), applyXformY(renderer, a.y),
				applyXformX(renderer, b.x), applyXformY(renderer, b.y));
		}
		return;
	}
	if(type == Points) {
		for(size_t i = 0; i < count; ++i) {
			Vector2f p = transform.transformPoint(vertices[i].position);
			applyColor(renderer, vertices[i].color);
			SDL_RenderPoint(renderer, applyXformX(renderer, p.x), applyXformY(renderer, p.y));
		}
		return;
	}

	std::vector<SDL_Vertex> sv(count);
	for(size_t i = 0; i < count; ++i) {
		Vector2f p = transform.transformPoint(vertices[i].position);
		sv[i].position = SDL_FPoint{applyXformX(renderer, p.x), applyXformY(renderer, p.y)};
		sv[i].color = fcolor(vertices[i].color);
		sv[i].tex_coord = SDL_FPoint{vertices[i].texCoords.x, vertices[i].texCoords.y};
	}
	std::vector<int> indices;
	if(type == Triangles) {
		indices.resize(count);
		for(size_t i = 0; i < count; ++i) indices[i] = static_cast<int>(i);
	} else if(type == TriangleStrip) {
		for(size_t i = 0; i + 2 < count; ++i) {
			if(i % 2 == 0) { indices.push_back(i); indices.push_back(i + 1); indices.push_back(i + 2); }
			else { indices.push_back(i + 1); indices.push_back(i); indices.push_back(i + 2); }
		}
	} else { // TriangleFan
		for(size_t i = 1; i + 1 < count; ++i) {
			indices.push_back(0); indices.push_back(static_cast<int>(i)); indices.push_back(static_cast<int>(i + 1));
		}
	}
	SDL_Texture* tex = texture ? texture->getNativeTexture(renderer) : nullptr;
	SDL_RenderGeometry(renderer, tex, sv.data(), static_cast<int>(sv.size()),
		indices.empty() ? nullptr : indices.data(), static_cast<int>(indices.size()));
}
} // namespace priv

// Frame capture (test/visual_ab.sh) -----------------------------------------

namespace {
// Set by request_frame_capture(); consumed by the next Window::display() of
// each window, so one request captures the whole frame (every window that
// presents afterwards) exactly once.
const char* pending_capture_tag = nullptr;

std::string sanitize_tag(const std::string& tag) {
	std::string out;
	for(char c : tag) out += (std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
	return out.empty() ? std::string("untitled") : out;
}

// Save one window's framebuffer as dir/<tag>-<name>-<WxH>[-N].bmp. Hidden and
// 1x1 windows are skipped: they are never on screen, so they are not part of a
// visual baseline (cDialog::begin makes a throwaway 1x1 window).
void capture_window(SDL_Renderer* renderer, SDL_Window* window, const char* forced_name, bool use_action_tag) {
	const char* dir = std::getenv("BOE_SHOT_DIR");
	// Name the file after the size actually saved (device pixels on HiDPI), so a
	// capture is honest about its resolution and A/B never pairs a 1x and a 2x
	// frame by accident.
	int w = 0, h = 0;
	SDL_GetWindowSizeInPixels(window, &w, &h);
	if(!dir || !renderer || w <= 1 || h <= 1) return;
	if(SDL_GetWindowFlags(window) & SDL_WINDOW_HIDDEN) return;
	const char* title = forced_name ? forced_name : SDL_GetWindowTitle(window);
	// Dialog frames are numbered in presentation order instead of by action, so
	// the same replay produces the same file names on both sides of an A/B run.
	static int dialog_frame = 0;
	std::string tag = use_action_tag && pending_capture_tag
		? std::string(pending_capture_tag)
		: "d" + std::to_string(++dialog_frame);
	std::string base = std::string(dir) + "/" + tag + "-"
		+ sanitize_tag(title && *title ? title : "window") + "-"
		+ std::to_string(w) + "x" + std::to_string(h);
	std::string path = base + ".bmp";
	// Two windows can share a title and size; never overwrite one.
	for(int dup = 2; std::filesystem::exists(path); ++dup) {
		path = base + "-" + std::to_string(dup) + ".bmp";
	}
	// Read the full drawable: reset the view, otherwise SDL_RenderReadPixels
	// covers the current viewport scaled up. The owning window re-applies its
	// view/scissor on the next draw.
	SDL_SetRenderViewport(renderer, nullptr);
	SDL_SetRenderScale(renderer, 1.0f, 1.0f);
	SDL_SetRenderClipRect(renderer, nullptr);
	if(SDL_Surface* surf = SDL_RenderReadPixels(renderer, nullptr)) {
		// BMP, not PNG: it is what test/imgdiff.py reads with no third-party
		// modules. Convert with sips/ImageMagick to look at it.
		SDL_SaveBMP(surf, path.c_str());
		SDL_DestroySurface(surf);
	}
}
} // namespace

namespace priv {
void request_frame_capture(const std::string& tag) {
	if(!std::getenv("BOE_SHOT_DIR")) return;
	// The tag is copied into a process-lifetime buffer: callers pass short
	// literals or temporary strings.
	static std::string owned;
	owned = tag;
	pending_capture_tag = owned.c_str();
}
} // namespace priv

// Transform ---------------------------------------------------------------

const Transform Transform::Identity;

Transform::Transform() {
	std::memset(m, 0, sizeof(m));
	m[0] = m[4] = m[8] = 1.0f;
}

Transform::Transform(float a00, float a01, float a02, float a10, float a11, float a12, float a20, float a21, float a22) {
	m[0] = a00; m[1] = a01; m[2] = a02;
	m[3] = a10; m[4] = a11; m[5] = a12;
	m[6] = a20; m[7] = a21; m[8] = a22;
}

Vector2f Transform::transformPoint(const Vector2f& p) const {
	return Vector2f{m[0] * p.x + m[1] * p.y + m[2], m[3] * p.x + m[4] * p.y + m[5]};
}

Transform Transform::getInverse() const {
	float det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
	if(det == 0) return Transform();
	float inv = 1.0f / det;
	return Transform(
		(m[4] * m[8] - m[5] * m[7]) * inv, (m[2] * m[7] - m[1] * m[8]) * inv, (m[1] * m[5] - m[2] * m[4]) * inv,
		(m[5] * m[6] - m[3] * m[8]) * inv, (m[0] * m[8] - m[2] * m[6]) * inv, (m[2] * m[3] - m[0] * m[5]) * inv,
		(m[3] * m[7] - m[4] * m[6]) * inv, (m[1] * m[6] - m[0] * m[7]) * inv, (m[0] * m[4] - m[1] * m[3]) * inv);
}

Transform& Transform::combine(const Transform& o) {
	Transform r = *this * o;
	*this = r;
	return *this;
}

Transform& Transform::translate(float x, float y) {
	Transform t(1, 0, x, 0, 1, y, 0, 0, 1);
	return combine(t);
}

Transform& Transform::rotate(float angle) {
	float rad = angle * 3.14159265358979323846f / 180.0f;
	float c = std::cos(rad), s = std::sin(rad);
	Transform t(c, -s, 0, s, c, 0, 0, 0, 1);
	return combine(t);
}

Transform& Transform::scale(float x, float y) {
	Transform t(x, 0, 0, 0, y, 0, 0, 0, 1);
	return combine(t);
}

Transform operator*(const Transform& a, const Transform& b) {
	const float* x = a.getMatrix(); const float* y = b.getMatrix();
	return Transform(
		x[0]*y[0]+x[1]*y[3]+x[2]*y[6], x[0]*y[1]+x[1]*y[4]+x[2]*y[7], x[0]*y[2]+x[1]*y[5]+x[2]*y[8],
		x[3]*y[0]+x[4]*y[3]+x[5]*y[6], x[3]*y[1]+x[4]*y[4]+x[5]*y[7], x[3]*y[2]+x[4]*y[5]+x[5]*y[8],
		x[6]*y[0]+x[7]*y[3]+x[8]*y[6], x[6]*y[1]+x[7]*y[4]+x[8]*y[7], x[6]*y[2]+x[7]*y[5]+x[8]*y[8]);
}
Transform& operator*=(Transform& a, const Transform& b) { a = a * b; return a; }

// BlendMode ---------------------------------------------------------------

bool operator==(const BlendMode& a, const BlendMode& b) { return a.colorSrcFactor == b.colorSrcFactor && a.colorDstFactor == b.colorDstFactor && a.alphaSrcFactor == b.alphaSrcFactor && a.alphaDstFactor == b.alphaDstFactor && a.colorEquation == b.colorEquation && a.alphaEquation == b.alphaEquation; }
bool operator!=(const BlendMode& a, const BlendMode& b) { return !(a == b); }

// VertexArray/RenderStates -------------------------------------------------

VertexArray::VertexArray(PrimitiveType type, size_t count) : primitiveType(type), vertices(count) {}

const RenderStates RenderStates::Default;
RenderStates::RenderStates() : blendMode(BlendMode::BlendAlpha), texture(nullptr), shader(nullptr) {}
RenderStates::RenderStates(const BlendMode& m) : blendMode(m), texture(nullptr), shader(nullptr) {}
RenderStates::RenderStates(const Transform& t) : transform(t), texture(nullptr), shader(nullptr) {}
RenderStates::RenderStates(const Texture* t) : texture(t), shader(nullptr) {}
RenderStates::RenderStates(const Shader* s) : texture(nullptr), shader(s) {}
RenderStates::RenderStates(const BlendMode& m, const Transform& t, const Texture* tx, const Shader* s) : blendMode(m), transform(t), texture(tx), shader(s) {}

// Shader ------------------------------------------------------------------

Texture* Shader::CurrentTexture = nullptr;
Shader::Shader() = default;
bool Shader::loadFromMemory(const std::string& v, const std::string& f) { vertexSource = v; fragmentSource = f; return true; }
bool Shader::loadFromFile(const std::string& f, Type) { FILE* fp = std::fopen(f.c_str(), "rb"); if(!fp) return false; std::fclose(fp); return true; }

// View --------------------------------------------------------------------

View::View() : center(0, 0), size(0, 0), viewport(0, 0, 1, 1) {}
View::View(const Vector2f& c, const Vector2f& s) : center(c), size(s), viewport(0, 0, 1, 1) {}
void View::reset(const FloatRect& rect) { center = Vector2f{rect.left + rect.width / 2, rect.top + rect.height / 2}; size = Vector2f{rect.width, rect.height}; viewport = FloatRect{0, 0, 1, 1}; rotation = 0; }
Transform View::getTransform() const {
	Transform t;
	t.translate(-center.x + size.x / 2, -center.y + size.y / 2);
	if(rotation != 0) t.rotate(rotation);
	return t;
}
Transform View::getInverseTransform() const { return getTransform().getInverse(); }

// Coordinate mapping -------------------------------------------------------

Vector2f RenderTarget::mapPixelToCoords(const Vector2i& point, const View& view) const {
	Vector2u ts = getSize();
	FloatRect vp = view.getViewport();
	Vector2f vs = view.getSize();
	if(vs.x <= 0 || vs.y <= 0) return Vector2f{static_cast<float>(point.x), static_cast<float>(point.y)};
	float px = (point.x - vp.left * ts.x) / (vp.width * ts.x) * vs.x;
	float py = (point.y - vp.top * ts.y) / (vp.height * ts.y) * vs.y;
	return Vector2f{px + view.getCenter().x - vs.x / 2, py + view.getCenter().y - vs.y / 2};
}

Vector2i RenderTarget::mapCoordsToPixel(const Vector2f& point, const View& view) const {
	Vector2u ts = getSize();
	FloatRect vp = view.getViewport();
	Vector2f vs = view.getSize();
	if(vs.x <= 0 || vs.y <= 0) return Vector2i{static_cast<int>(point.x), static_cast<int>(point.y)};
	float px = (point.x - view.getCenter().x + vs.x / 2) / vs.x * vp.width * ts.x + vp.left * ts.x;
	float py = (point.y - view.getCenter().y + vs.y / 2) / vs.y * vp.height * ts.y + vp.top * ts.y;
	return Vector2i{static_cast<int>(px), static_cast<int>(py)};
}

// Texture -----------------------------------------------------------------

Texture::Texture() : gpuTextures(std::make_shared<std::map<SDL_Renderer*, SDL_Texture*>>()) {
	priv::registerTextureCache(gpuTextures);
}
Texture::Texture(const Image& image) : gpuTextures(std::make_shared<std::map<SDL_Renderer*, SDL_Texture*>>()) {
	priv::registerTextureCache(gpuTextures);
	loadFromImage(image);
}
Texture::Texture(const Texture& other)
	: surface(other.surface), gpuTextures(other.gpuTextures),
	  smoothFlag(other.smoothFlag), repeatedFlag(other.repeatedFlag) {
	priv::registerTextureCache(gpuTextures);
}
Texture& Texture::operator=(const Texture& other) {
	if(this == &other) return *this;
	if(gpuTextures != other.gpuTextures) {
		invalidateGpu();
		gpuTextures = other.gpuTextures;
		priv::registerTextureCache(gpuTextures);
	}
	surface = other.surface;
	smoothFlag = other.smoothFlag;
	repeatedFlag = other.repeatedFlag;
	return *this;
}
Texture::~Texture() {
	// Copies share the cache map with the original. Destroying a transient copy
	// (scrollbar code does "ui::Texture x = *global;") must not throw away the
	// still-in-use native textures of the other owners; only the last one
	// releases the GPU resources.
	if(gpuTextures && gpuTextures.use_count() == 1) invalidateGpu();
}

void Texture::invalidateGpu() {
	if(!gpuTextures) return;
	for(auto& p : *gpuTextures) {
		// Textures owned by a destroyed renderer were already freed by SDL;
		// destroying them again would be a use-after-free.
		if(p.second && priv::isRendererAlive(p.first)) SDL_DestroyTexture(p.second);
	}
	gpuTextures->clear();
}

void Texture::setSurface(SDL_Surface* s) {
	invalidateGpu();
	surface.reset(s);
}

bool Texture::loadFromFile(const std::string& filename) {
	SDL_Surface* raw = IMG_Load(filename.c_str());
	if(!raw) return false;
	SDL_Surface* conv = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
	SDL_DestroySurface(raw);
	if(!conv) return false;
	setSurface(conv);
	return true;
}

bool Texture::loadFromImage(const Image& image) {
	if(!image.getSurface()) return false;
	SDL_Surface* conv = SDL_ConvertSurface(image.getSurface(), SDL_PIXELFORMAT_RGBA32);
	if(!conv) return false;
	setSurface(conv);
	return true;
}

bool Texture::create(unsigned width, unsigned height) {
	SDL_Surface* s = SDL_CreateSurface(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32);
	if(!s) return false;
	SDL_FillSurfaceRect(s, nullptr, SDL_MapSurfaceRGBA(s, 0, 0, 0, 0));
	setSurface(s);
	return true;
}

bool Texture::update(const Image& image) {
	if(!image.getSurface()) return false;
	SDL_Surface* conv = SDL_ConvertSurface(image.getSurface(), SDL_PIXELFORMAT_RGBA32);
	if(!conv) return false;
	setSurface(conv);
	return true;
}

bool Texture::update(const Uint8* pixels) {
	if(!surface || !pixels) return false;
	std::memcpy(surface->pixels, pixels, static_cast<size_t>(surface->pitch) * surface->h);
	invalidateGpu();
	return true;
}

bool Texture::update(const Uint8* pixels, unsigned width, unsigned height, unsigned x, unsigned y) {
	if(!surface || !pixels) return false;
	if(x + width > static_cast<unsigned>(surface->w) || y + height > static_cast<unsigned>(surface->h)) return false;
	const Uint8* src = pixels;
	for(unsigned row = 0; row < height; ++row) {
		std::memcpy(static_cast<Uint8*>(surface->pixels) + (y + row) * surface->pitch + x * 4, src + row * width * 4, width * 4);
	}
	invalidateGpu();
	return true;
}

Vector2u Texture::getSize() const {
	return surface ? Vector2u{static_cast<unsigned>(surface->w), static_cast<unsigned>(surface->h)} : Vector2u{0, 0};
}

Image Texture::copyToImage() const {
	Image img;
	if(surface) {
		SDL_Surface* copy = SDL_ConvertSurface(surface.get(), SDL_PIXELFORMAT_RGBA32);
		img.setSurface(copy);
	}
	return img;
}

// Sampling policy for game art. The art is 1x pixel art, so nearest keeps it
// pixel-crisp when magnified by the UI scale; linear makes it soft. Set
// BOE_ART_FILTER=linear to compare. (Text is rasterised at device resolution and
// drawn 1:1, so this does not affect it.)
SDL_ScaleMode artScaleMode() {
	static int mode = -1;
	if(mode < 0) {
		const char* env = std::getenv("BOE_ART_FILTER");
		mode = (env && std::string(env) == "linear") ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
	}
	return static_cast<SDL_ScaleMode>(mode);
}

SDL_Texture* Texture::getNativeTexture(SDL_Renderer* renderer) const {
	if(!surface || !renderer) return nullptr;
	// Creating a texture on a dead renderer would fail (or, worse, succeed on
	// an unrelated renderer that reused the address). Caches for dead
	// renderers are purged in unregisterRenderer, so this is a safety net.
	if(!priv::isRendererAlive(renderer)) return nullptr;
	auto it = gpuTextures->find(renderer);
	if(it != gpuTextures->end()) return it->second;
	SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, surface.get());
	if(!tex) {
		if(std::getenv("BOE_DEBUG_RENDER")) std::fprintf(stderr, "CreateTextureFromSurface failed: %s (surface %dx%d)\n", SDL_GetError(), surface->w, surface->h);
		return nullptr;
	}
	SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
	SDL_SetTextureScaleMode(tex, smoothFlag ? SDL_SCALEMODE_LINEAR : artScaleMode());
	(*gpuTextures)[renderer] = tex;
	return tex;
}

// Image -------------------------------------------------------------------

Image::Image() = default;
Image::~Image() = default;

bool Image::loadFromFile(const std::string& filename) {
	SDL_Surface* raw = IMG_Load(filename.c_str());
	if(!raw) return false;
	SDL_Surface* conv = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
	SDL_DestroySurface(raw);
	if(!conv) return false;
	surface.reset(conv);
	return true;
}

bool Image::loadFromStream(InputStream& stream) {
	Int64 sz = stream.getSize();
	if(sz <= 0) return false;
	std::vector<Uint8> data(static_cast<size_t>(sz));
	if(stream.read(data.data(), sz) != sz) return false;
	SDL_IOStream* io = SDL_IOFromConstMem(data.data(), static_cast<size_t>(sz));
	if(!io) return false;
	SDL_Surface* raw = IMG_Load_IO(io, true);
	if(!raw) return false;
	SDL_Surface* conv = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
	SDL_DestroySurface(raw);
	if(!conv) return false;
	surface.reset(conv);
	return true;
}

bool Image::saveToFile(const std::string& filename) const { return surface && IMG_SavePNG(surface.get(), filename.c_str()); }

bool Image::create(unsigned width, unsigned height, const Color& color) {
	SDL_Surface* s = SDL_CreateSurface(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32);
	if(!s) return false;
	SDL_FillSurfaceRect(s, nullptr, SDL_MapSurfaceRGBA(s, color.r, color.g, color.b, color.a));
	surface.reset(s);
	return true;
}

bool Image::create(unsigned width, unsigned height, const Uint8* pixels) {
	SDL_Surface* s = SDL_CreateSurface(static_cast<int>(width), static_cast<int>(height), SDL_PIXELFORMAT_RGBA32);
	if(!s) return false;
	std::memcpy(s->pixels, pixels, static_cast<size_t>(s->pitch) * s->h);
	surface.reset(s);
	return true;
}

Vector2u Image::getSize() const { return surface ? Vector2u{static_cast<unsigned>(surface->w), static_cast<unsigned>(surface->h)} : Vector2u{0, 0}; }

void Image::copy(const Image& source, unsigned destX, unsigned destY, const IntRect& sourceRect, bool) {
	if(!surface || !source.surface) return;
	SDL_Rect src{};
	SDL_Rect* srcPtr = nullptr;
	if(sourceRect.width != 0 || sourceRect.height != 0) {
		src = SDL_Rect{sourceRect.left, sourceRect.top, sourceRect.width, sourceRect.height};
		srcPtr = &src;
	}
	SDL_Rect dst{static_cast<int>(destX), static_cast<int>(destY), 0, 0};
	SDL_BlitSurface(source.surface.get(), srcPtr, surface.get(), &dst);
}

void Image::createMaskFromColor(const Color& color, Uint8 alpha) {
	if(!surface) return;
	Uint32 key = SDL_MapSurfaceRGBA(surface.get(), color.r, color.g, color.b, color.a);
	Uint32 replacement = SDL_MapSurfaceRGBA(surface.get(), 0, 0, 0, alpha);
	Uint32* px = static_cast<Uint32*>(surface->pixels);
	for(int i = 0; i < surface->w * surface->h; ++i) if(px[i] == key) px[i] = replacement;
}

Color Image::getPixel(unsigned x, unsigned y) const {
	if(!surface || x >= static_cast<unsigned>(surface->w) || y >= static_cast<unsigned>(surface->h)) return Color::Transparent;
	Uint8 r, g, b, a;
	SDL_ReadSurfacePixel(surface.get(), static_cast<int>(x), static_cast<int>(y), &r, &g, &b, &a);
	return Color{r, g, b, a};
}

void Image::setPixel(unsigned x, unsigned y, const Color& color) {
	if(!surface || x >= static_cast<unsigned>(surface->w) || y >= static_cast<unsigned>(surface->h)) return;
	SDL_WriteSurfacePixel(surface.get(), static_cast<int>(x), static_cast<int>(y), color.r, color.g, color.b, color.a);
}

const Uint8* Image::getPixelsPtr() const { return surface ? static_cast<const Uint8*>(surface->pixels) : nullptr; }

// Font --------------------------------------------------------------------

static bool ttfReady = false;
static void ensureTtf() { if(!ttfReady) { TTF_Init(); ttfReady = true; } }

Font::Font() { ensureTtf(); }
Font::~Font() {
	for(auto& p : fonts) if(p.second) TTF_CloseFont(p.second);
	fonts.clear();
}

bool Font::loadFromFile(const std::string& f) {
	ensureTtf();
	filename = f;
	for(auto& p : fonts) if(p.second) TTF_CloseFont(p.second);
	fonts.clear();
	glyphCache.clear();
	TTF_Font* test = TTF_OpenFont(f.c_str(), 12);
	if(!test) return false;
	TTF_CloseFont(test);
	return true;
}

TTF_Font* Font::getTtfFont(unsigned characterSize, bool bold, bool italic, bool underline) const {
	ensureTtf();
	unsigned key = characterSize | (bold ? 0x10000u : 0) | (italic ? 0x20000u : 0) | (underline ? 0x40000u : 0);
	auto it = fonts.find(key);
	if(it != fonts.end()) return it->second;
	TTF_Font* f = TTF_OpenFont(filename.c_str(), static_cast<float>(characterSize > 0 ? characterSize : 12));
	if(!f) return nullptr;
	int style = TTF_STYLE_NORMAL;
	if(bold) style |= TTF_STYLE_BOLD;
	if(italic) style |= TTF_STYLE_ITALIC;
	if(underline) style |= TTF_STYLE_UNDERLINE;
	TTF_SetFontStyle(f, style);
	fonts[key] = f;
	return f;
}

const Font::Glyph& Font::getGlyph(Uint32 code, unsigned characterSize, bool bold) const {
	Uint32 key = code ^ (characterSize << 16) ^ (bold ? 0x80000000u : 0);
	auto it = glyphCache.find(key);
	if(it != glyphCache.end()) return it->second;
	Glyph glyph;
	TTF_Font* f = getTtfFont(characterSize, bold);
	if(f) {
		int minx, maxx, miny, maxy, advance;
		if(TTF_GetGlyphMetrics(f, code, &minx, &maxx, &miny, &maxy, &advance)) {
			glyph.advance = advance;
			glyph.bounds = FloatRect{static_cast<float>(minx), static_cast<float>(miny), static_cast<float>(maxx - minx), static_cast<float>(maxy - miny)};
		}
	}
	glyph.texture = &dummyTexture;
	return glyphCache[key] = glyph;
}

float Font::getKerning(Uint32 first, Uint32 second, unsigned characterSize) const {
	TTF_Font* f = getTtfFont(characterSize);
	if(!f) return 0;
	int kern = 0;
	TTF_GetGlyphKerning(f, first, second, &kern);
	return static_cast<float>(kern);
}

float Font::getLineSpacing(unsigned characterSize) const {
	TTF_Font* f = getTtfFont(characterSize);
	return f ? static_cast<float>(TTF_GetFontHeight(f)) : 0;
}

float Font::getUnderlinePosition(unsigned characterSize) const { return getLineSpacing(characterSize) * 0.8f; }
float Font::getUnderlineThickness(unsigned characterSize) const { return std::max(1.0f, getLineSpacing(characterSize) * 0.05f); }

const Texture& Font::getTexture(unsigned characterSize) const {
	if(dummyTexture.getSize().x == 0) dummyTexture.create(128, 128);
	return dummyTexture;
}

SDL_Renderer* Font::rendererForText() const { return priv::mainRenderer(); }

// Text --------------------------------------------------------------------

Text::Text() = default;
Text::Text(const String& s, const Font& f, unsigned size) : string(s), font(&f), characterSize(size) {}

void Text::setString(const String& s) { string = s; }
void Text::setString(const std::string& s) { string = String::fromUtf8(s.begin(), s.end()); }
void Text::setString(const char* s) { string = String::fromUtf8(s, s + std::strlen(s)); }
void Text::setFont(const Font& f) { font = &f; }
void Text::setCharacterSize(unsigned size) { characterSize = size; }

FloatRect Text::getLocalBounds() const {
	if(!font) return FloatRect{};
	TTF_Font* f = font->getTtfFont(characterSize, textStyle & Bold, textStyle & Italic, textStyle & Underlined);
	if(!f) return FloatRect{};
	std::string utf8 = utf8Str(string);
	int w = 0, h = 0;
	TTF_GetStringSize(f, utf8.c_str(), utf8.size(), &w, &h);
	return FloatRect{0, 0, static_cast<float>(w), static_cast<float>(h)};
}

FloatRect Text::getGlobalBounds() const {
	FloatRect b = getLocalBounds();
	b.left += position.x; b.top += position.y;
	return b;
}

Vector2f Text::findCharacterPos(std::size_t index) const {
	if(!font) return position;
	std::string prefix = utf8Str(string.substring(0, index));
	TTF_Font* f = font->getTtfFont(characterSize, textStyle & Bold, textStyle & Italic, textStyle & Underlined);
	int w = 0, h = 0;
	if(f) TTF_GetStringSize(f, prefix.c_str(), prefix.size(), &w, &h);
	return Vector2f{position.x + w * scale.x, position.y};
}

static std::map<std::string, Texture> textCache;

void Text::draw(RenderTarget& target, const RenderStates& states) const {
	if(!font || string.isEmpty()) return;
	SDL_Renderer* renderer = target.getRenderer();
	if(!renderer) return;
	std::string utf8 = utf8Str(string);
	char keybuf[96];
	std::snprintf(keybuf, sizeof(keybuf), "|%u|%u|%u,%u,%u,%u|%.1f", characterSize, textStyle, fillColor.r, fillColor.g, fillColor.b, fillColor.a, outlineThickness);
	std::string key = utf8 + keybuf;
	auto it = textCache.find(key);
	if(it == textCache.end()) {
		TTF_Font* f = font->getTtfFont(characterSize, textStyle & Bold, textStyle & Italic, textStyle & Underlined);
		if(!f) return;
		SDL_Surface* surf = TTF_RenderText_Blended(f, utf8.c_str(), utf8.size(), SDL_Color{fillColor.r, fillColor.g, fillColor.b, fillColor.a});
		if(!surf) return;
		Texture tex;
		Image img;
		img.setSurface(SDL_ConvertSurface(surf, SDL_PIXELFORMAT_RGBA32));
		SDL_DestroySurface(surf);
		tex.loadFromImage(img);
		it = textCache.emplace(key, tex).first;
		if(textCache.size() > 512) textCache.erase(textCache.begin());
	}
	const Texture& tex = it->second;
	SDL_Texture* native = tex.getNativeTexture(renderer);
	if(!native) return;
	Vector2u sz = tex.getSize();
	if(std::getenv("BOE_DEBUG_TEXT")) {
		int cw = 0, ch = 0;
		SDL_GetRenderOutputSize(renderer, &cw, &ch);
		std::fprintf(stderr, "Text::draw size=%u col=%u,%u,%u,%u pos=%.0f,%.0f dst=%.0fx%.0f out=%dx%d target=%s str='%s'\n",
			characterSize, fillColor.r, fillColor.g, fillColor.b, fillColor.a,
			position.x, position.y, sz.x * scale.x, sz.y * scale.y, cw, ch,
			SDL_GetRenderTarget(renderer) ? "RT" : "WIN", utf8.c_str());
	}
	SDL_SetRenderDrawBlendMode(renderer, priv::toSdlBlend(states.blendMode));
	SDL_SetTextureColorMod(native, 255, 255, 255);
	SDL_SetTextureAlphaMod(native, 255);
	SDL_FRect dst = priv::applyXform(renderer, SDL_FRect{
		position.x - origin.x,
		position.y - origin.y,
		sz.x * scale.x,
		sz.y * scale.y,
	});
	SDL_RenderTexture(renderer, native, nullptr, &dst);
}

// Shape -------------------------------------------------------------------

FloatRect Shape::getGlobalBounds() const {
	size_t n = getPointCount();
	if(n == 0) return FloatRect{};
	Vector2f p = getPoint(0);
	float minx = p.x, maxx = p.x, miny = p.y, maxy = p.y;
	for(size_t i = 1; i < n; ++i) {
		p = getPoint(i);
		minx = std::min(minx, p.x); maxx = std::max(maxx, p.x);
		miny = std::min(miny, p.y); maxy = std::max(maxy, p.y);
	}
	return FloatRect{minx + position.x, miny + position.y, maxx - minx, maxy - miny};
}

void Shape::draw(RenderTarget& target, const RenderStates& states) const {
	size_t n = getPointCount();
	if(n < 3) return;
	if(texture) {
		SDL_Renderer* r = target.getRenderer();
		SDL_Texture* native = r ? texture->getNativeTexture(r) : nullptr;
		if(native) {
			FloatRect b = getGlobalBounds();
			SDL_FRect dst = priv::applyXform(r, SDL_FRect{b.left, b.top, b.width, b.height});
			SDL_SetRenderDrawBlendMode(r, priv::toSdlBlend(states.blendMode));
			SDL_SetTextureBlendMode(native, SDL_BLENDMODE_BLEND);
			SDL_RenderTextureTiled(r, native, nullptr, 1.0f, &dst);
			return;
		}
	}
	std::vector<Vertex> verts(n);
	for(size_t i = 0; i < n; ++i) {
		Vector2f p = getPoint(i);
		verts[i].position = Vector2f{p.x + position.x, p.y + position.y};
		verts[i].color = fillColor;
	}
	target.draw(verts.data(), verts.size(), TriangleFan, states);
	if(outlineThickness != 0) {
		for(size_t i = 0; i < n; ++i) {
			Vector2f a = verts[i].position;
			Vector2f b = verts[(i + 1) % n].position;
			SDL_Renderer* r = target.getRenderer();
			if(!r) return;
			SDL_SetRenderDrawBlendMode(r, priv::toSdlBlend(states.blendMode));
			priv::applyColor(r, outlineColor);
			SDL_RenderLine(r, priv::applyXformX(r, a.x), priv::applyXformY(r, a.y),
				priv::applyXformX(r, b.x), priv::applyXformY(r, b.y));
		}
	}
}

RectangleShape::RectangleShape(const Vector2f& s) : size(s) {}
Vector2f RectangleShape::getPoint(size_t i) const {
	switch(i) { case 0: return {0, 0}; case 1: return {size.x, 0}; case 2: return {size.x, size.y}; default: return {0, size.y}; }
}

CircleShape::CircleShape(float r, size_t count) : radius(r), pointCount(count) {}
Vector2f CircleShape::getPoint(size_t i) const {
	float angle = static_cast<float>(i) * 2.0f * 3.14159265358979323846f / pointCount;
	return Vector2f{radius + radius * std::cos(angle), radius + radius * std::sin(angle)};
}

ConvexShape::ConvexShape(size_t count) : points(count) {}

// Sprite ------------------------------------------------------------------

Sprite::Sprite() = default;
Sprite::Sprite(const Texture& t) : texture(&t) { textureRect = IntRect{0, 0, static_cast<int>(t.getSize().x), static_cast<int>(t.getSize().y)}; }
Sprite::Sprite(const Texture& t, const IntRect& rect) : texture(&t), textureRect(rect) {}
void Sprite::setTexture(const Texture& t, bool resetRect) {
	texture = &t;
	if(resetRect) textureRect = IntRect{0, 0, static_cast<int>(t.getSize().x), static_cast<int>(t.getSize().y)};
}
FloatRect Sprite::getLocalBounds() const {
	return FloatRect{0, 0, textureRect.width * scale.x, textureRect.height * scale.y};
}
FloatRect Sprite::getGlobalBounds() const {
	FloatRect b = getLocalBounds();
	b.left += position.x - origin.x; b.top += position.y - origin.y;
	return b;
}
void Sprite::draw(RenderTarget& target, const RenderStates& states) const {
	if(std::getenv("BOE_DEBUG_RENDER") && textureRect.width == 278) {
		SDL_Rect cr{}; SDL_GetRenderClipRect(target.getRenderer(), &cr);
		float sx=1, sy=1; SDL_GetRenderScale(target.getRenderer(), &sx, &sy);
		SDL_Rect vp{}; SDL_GetRenderViewport(target.getRenderer(), &vp);
		SDL_Texture* st = texture ? texture->getNativeTexture(target.getRenderer()) : nullptr;
		float tw=0, th=0; if(st) SDL_GetTextureSize(st, &tw, &th);
		std::fprintf(stderr, "Sprite::draw rect=%d,%d,%d,%d pos=%g,%g scl=%g,%g col=%u,%u,%u,%u sfTex=%p sdlTex=%p currentTarget=%p\n", textureRect.left, textureRect.top, textureRect.width, textureRect.height, position.x, position.y, scale.x, scale.y, color.r, color.g, color.b, color.a, (void*)texture, (void*)st, (void*)SDL_GetRenderTarget(target.getRenderer()));
	}
	if(!texture) return;
	SDL_Renderer* r = target.getRenderer();
	if(!r) return;
	SDL_Texture* tex = texture->getNativeTexture(r);
	if(!tex) return;
	SDL_SetRenderDrawBlendMode(r, priv::toSdlBlend(states.blendMode));
	SDL_SetTextureColorMod(tex, color.r, color.g, color.b);
	SDL_SetTextureAlphaMod(tex, color.a);
	SDL_FRect src{static_cast<float>(textureRect.left), static_cast<float>(textureRect.top),
		static_cast<float>(textureRect.width), static_cast<float>(textureRect.height)};
	SDL_FRect dst = priv::applyXform(r, SDL_FRect{position.x - origin.x, position.y - origin.y,
		textureRect.width * scale.x, textureRect.height * scale.y});
	bool drew = SDL_RenderTexture(r, tex, &src, &dst);
	if(!drew && std::getenv("BOE_DEBUG_RENDER")) std::fprintf(stderr, "SDL_RenderTexture failed: %s\n", SDL_GetError());
	SDL_SetTextureColorMod(tex, 255, 255, 255);
	SDL_SetTextureAlphaMod(tex, 255);
}

// RenderTexture ------------------------------------------------------------

RenderTexture::RenderTexture() = default;
RenderTexture::~RenderTexture() {
	// Only destroy the target if the renderer that created it is still the
	// one living at that address; otherwise SDL already freed it along with
	// its renderer (and the address may since have been reused).
	if(target && targetGeneration && targetGeneration == priv::rendererGeneration(createdWith))
		SDL_DestroyTexture(target);
}

bool RenderTexture::create(unsigned w, unsigned h) {
	if(std::getenv("BOE_DEBUG_RENDER")) std::fprintf(stderr, "RT create %ux%u\n", w, h);
	size = Vector2u{w, h};
	texture.create(w, h);
	currentView.reset(FloatRect{0, 0, static_cast<float>(w), static_cast<float>(h)});
	defaultView = currentView;
	active = false;
	return ensureTarget();
}

bool RenderTexture::setActive(bool a) {
	if(!ensureTarget()) return false;
	if(a) {
		SDL_SetRenderTarget(renderer, target);
		applyStoredScissor(renderer);
		priv::applyViewToRenderer(renderer, currentView, size);
	} else {
		SDL_SetRenderTarget(renderer, nullptr);
		priv::restoreWindowClip(renderer);
	}
	active = a;
	return true;
}

void RenderTexture::syncTexture() const {
	if(!renderer || !target) return;
	SDL_SetRenderTarget(renderer, target);
	priv::applyViewToRenderer(renderer, currentView, size);
	// Metal/other GPU backends queue draw commands; without a flush the
	// readback below can capture a cleared or stale buffer (this produced
	// black dialog backgrounds and tiled-text ghosts).
	SDL_FlushRenderer(renderer);
	SDL_Surface* raw = SDL_RenderReadPixels(renderer, nullptr);
	if(raw) {
		SDL_Surface* surf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
		SDL_DestroySurface(raw);
		if(surf) texture.setSurface(surf);
	}
	SDL_SetRenderTarget(renderer, nullptr);
	priv::restoreWindowClip(renderer);
	dirty = false;
}

void RenderTexture::mirrorFrom(const Texture& src, const IntRect& srcRect) {
	// The tessel mirror is a static crop of the source image; build it on the
	// CPU instead of rendering on the GPU and reading pixels back (the
	// readback is unreliable on some backends and poisoned tessels with
	// black or stale content, which tiled over entire dialogs).
	Image full = src.copyToImage();
	SDL_Surface* crop = SDL_CreateSurface(srcRect.width, srcRect.height, SDL_PIXELFORMAT_RGBA32);
	if(!crop) return;
	SDL_Rect sr{srcRect.left, srcRect.top, srcRect.width, srcRect.height};
	SDL_Rect dp{0, 0, srcRect.width, srcRect.height};
	// SDL3 returns true on success (the SDL2 int-returning API returned 0).
	if(!SDL_BlitSurface(full.getSurface(), &sr, crop, &dp)) {
		SDL_DestroySurface(crop);
		return;
	}
	size = Vector2u{static_cast<unsigned>(srcRect.width), static_cast<unsigned>(srcRect.height)};
	texture.setSurface(crop);
	dirty = false;
}

const Texture& RenderTexture::getTexture() const {
	if(dirty) syncTexture();
	return texture;
}

void RenderTexture::display() {
	if(!ensureTarget()) return;
	if(std::getenv("BOE_DEBUG_RENDER") && size.x == 278) std::fprintf(stderr, "RT display %ux%u renderer=%p main=%p target=%p current=%p\n", size.x, size.y, (void*)renderer, (void*)priv::mainRenderer(), (void*)target, (void*)SDL_GetRenderTarget(renderer));
	// Make sure our own texture is the active target before reading pixels back;
	// SDL_RenderReadPixels reads from the currently-bound target.
	SDL_SetRenderTarget(renderer, target);
	applyStoredScissor(renderer);
	priv::applyViewToRenderer(renderer, currentView, size);
	SDL_FlushRenderer(renderer);
	SDL_Surface* raw = SDL_RenderReadPixels(renderer, nullptr);
	if(raw) {
		SDL_Surface* surf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
		SDL_DestroySurface(raw);
		if(surf) {
			const char* shot = std::getenv("BOE_RT_SCREENSHOT");
			if(shot) {
				static int rtCounter = 0;
				std::string path = std::string(shot) + "-" + std::to_string(rtCounter++) + "-" + std::to_string(size.x) + "x" + std::to_string(size.y) + ".png";
				IMG_SavePNG(surf, path.c_str());
			}
			texture.setSurface(surf);
		}
	}
	SDL_SetRenderTarget(renderer, nullptr);
	priv::restoreWindowClip(renderer);
	dirty = false;
	active = false;
}

void RenderTexture::clear(const Color& color) {
	if(!ensureTarget()) return;
	SDL_SetRenderTarget(renderer, target);
	applyStoredScissor(renderer);
	priv::applyViewToRenderer(renderer, currentView, size);
	SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
	SDL_RenderClear(renderer);
	dirty = true;
}

void RenderTexture::draw(const Drawable& d, const RenderStates& states) {
	if(ensureTarget()) { SDL_SetRenderTarget(renderer, target); applyStoredScissor(renderer); priv::applyViewToRenderer(renderer, currentView, size); }
	if(std::getenv("BOE_DEBUG_RENDER") && size.x == 278) std::fprintf(stderr, "RT::draw size=278 target=%p renderer=%p\n", (void*)target, (void*)renderer);
	d.draw(*this, states);
	dirty = true;
}

void RenderTexture::draw(const Vertex* vertices, size_t count, PrimitiveType type, const RenderStates& states) {
	if(!ensureTarget()) return;
	SDL_SetRenderTarget(renderer, target);
	applyStoredScissor(renderer);
	priv::applyViewToRenderer(renderer, currentView, size);
	SDL_SetRenderDrawBlendMode(renderer, priv::toSdlBlend(states.blendMode));
	priv::drawVertices(renderer, vertices, count, type, states.transform, states.texture);
	dirty = true;
}

void RenderTexture::setScissor(const IntRect& rect) {
	scissorActive = true;
	scissorValue = rect;
	if(renderer) { SDL_Rect r{rect.left, rect.top, rect.width, rect.height}; SDL_SetRenderClipRect(renderer, &r); }
}
void RenderTexture::clearScissor() {
	scissorActive = false;
	if(renderer) SDL_SetRenderClipRect(renderer, nullptr);
}

// Window -------------------------------------------------------------------

Keyboard::Key priv::keyFromSdl(SDL_Keycode key) {
	if(key >= SDLK_A && key <= SDLK_Z) return static_cast<Keyboard::Key>(Keyboard::A + (key - SDLK_A));
	if(key >= SDLK_0 && key <= SDLK_9) return static_cast<Keyboard::Key>(Keyboard::Num0 + (key - SDLK_0));
	// F1-F12 have contiguous keycodes; F13+ do not, and the numeric range
	// F1..F15 would wrongly swallow PrintScreen/ScrollLock/Pause/Insert/Home/
	// PageUp/End/PageDown and the arrow keys (their keycodes lie between).
	if(key >= SDLK_F1 && key <= SDLK_F12) return static_cast<Keyboard::Key>(Keyboard::F1 + (key - SDLK_F1));
	switch(key) {
		case SDLK_F13: return Keyboard::F13;
		case SDLK_F14: return Keyboard::F14;
		case SDLK_F15: return Keyboard::F15;
		// Numpad digit keycodes are not in ascending order (KP_0 = 0x62,
		// KP_9 = 0x61), so a numeric range check silently matched nothing.
		case SDLK_KP_0: return Keyboard::Numpad0;
		case SDLK_KP_1: return Keyboard::Numpad1;
		case SDLK_KP_2: return Keyboard::Numpad2;
		case SDLK_KP_3: return Keyboard::Numpad3;
		case SDLK_KP_4: return Keyboard::Numpad4;
		case SDLK_KP_5: return Keyboard::Numpad5;
		case SDLK_KP_6: return Keyboard::Numpad6;
		case SDLK_KP_7: return Keyboard::Numpad7;
		case SDLK_KP_8: return Keyboard::Numpad8;
		case SDLK_KP_9: return Keyboard::Numpad9;
		case SDLK_ESCAPE: return Keyboard::Escape;
		case SDLK_LCTRL: return Keyboard::LControl;
		case SDLK_LSHIFT: return Keyboard::LShift;
		case SDLK_LALT: return Keyboard::LAlt;
		case SDLK_LGUI: return Keyboard::LSystem;
		case SDLK_RCTRL: return Keyboard::RControl;
		case SDLK_RSHIFT: return Keyboard::RShift;
		case SDLK_RALT: return Keyboard::RAlt;
		case SDLK_RGUI: return Keyboard::RSystem;
		case SDLK_MENU: return Keyboard::Menu;
		case SDLK_LEFTBRACKET: return Keyboard::LBracket;
		case SDLK_RIGHTBRACKET: return Keyboard::RBracket;
		case SDLK_SEMICOLON: return Keyboard::Semicolon;
		case SDLK_COMMA: return Keyboard::Comma;
		case SDLK_PERIOD: return Keyboard::Period;
		case SDLK_APOSTROPHE: return Keyboard::Apostrophe;
		case SDLK_SLASH: return Keyboard::Slash;
		case SDLK_BACKSLASH: return Keyboard::Backslash;
		case SDLK_GRAVE: return Keyboard::Grave;
		case SDLK_EQUALS: return Keyboard::Equal;
		case SDLK_MINUS: return Keyboard::Hyphen;
		case SDLK_SPACE: return Keyboard::Space;
		case SDLK_RETURN: return Keyboard::Enter;
		case SDLK_BACKSPACE: return Keyboard::Backspace;
		case SDLK_TAB: return Keyboard::Tab;
		case SDLK_PAGEUP: return Keyboard::PageUp;
		case SDLK_PAGEDOWN: return Keyboard::PageDown;
		case SDLK_END: return Keyboard::End;
		case SDLK_HOME: return Keyboard::Home;
		case SDLK_INSERT: return Keyboard::Insert;
		case SDLK_DELETE: return Keyboard::Delete;
		case SDLK_PLUS: return Keyboard::Add;
		case SDLK_KP_PLUS: return Keyboard::Add;
		case SDLK_KP_MINUS: return Keyboard::Subtract;
		case SDLK_KP_MULTIPLY: return Keyboard::Multiply;
		case SDLK_KP_DIVIDE: return Keyboard::Divide;
		case SDLK_LEFT: return Keyboard::Left;
		case SDLK_RIGHT: return Keyboard::Right;
		case SDLK_UP: return Keyboard::Up;
		case SDLK_DOWN: return Keyboard::Down;
		case SDLK_PAUSE: return Keyboard::Pause;
		default: return Keyboard::Unknown;
	}
}

static Mouse::Button sdlToUiButton(Uint8 b) {
	switch(b) { case SDL_BUTTON_LEFT: return Mouse::Left; case SDL_BUTTON_RIGHT: return Mouse::Right; case SDL_BUTTON_MIDDLE: return Mouse::Middle; case SDL_BUTTON_X1: return Mouse::XButton1; case SDL_BUTTON_X2: return Mouse::XButton2; default: return Mouse::Left; }
}

VideoMode VideoMode::getDesktopMode() {
	// SDL3 initializes subsystems lazily, but display enumeration requires the
	// video subsystem to be up; the game queries the desktop mode before the
	// first window exists, so make sure video is initialized. SDL_Init is
	// reference counted and safe to call again.
	SDL_Init(SDL_INIT_VIDEO);
	SDL_DisplayID id = SDL_GetPrimaryDisplay();
	const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(id);
	return mode ? VideoMode{static_cast<unsigned>(mode->w), static_cast<unsigned>(mode->h), 32} : VideoMode{1920, 1080, 32};
}
bool VideoMode::isValid() const { return width > 0 && height > 0; }

bool Keyboard::isKeyPressed(Key key) {
	SDL_Keymod mod = SDL_KMOD_NONE;
	SDL_Scancode sc = SDL_GetScancodeFromKey(static_cast<SDL_Keycode>(key), &mod);
	const bool* state = SDL_GetKeyboardState(nullptr);
	return sc != SDL_SCANCODE_UNKNOWN && state[sc];
}

Vector2i Mouse::getPosition() { float x, y; SDL_GetGlobalMouseState(&x, &y); return Vector2i{static_cast<int>(x), static_cast<int>(y)}; }
Vector2i Mouse::getPosition(const Window& relativeTo) {
	// SDL_GetMouseState is relative to the window that currently has mouse
	// focus, which may be the minimap or a dialog. Always answer for the
	// requested window instead.
	float gx = 0, gy = 0;
	SDL_GetGlobalMouseState(&gx, &gy);
	int wx = 0, wy = 0;
	if(SDL_Window* win = relativeTo.getSdlWindow())
		SDL_GetWindowPosition(win, &wx, &wy);
	return Vector2i{static_cast<int>(gx) - wx, static_cast<int>(gy) - wy};
}
void Mouse::setPosition(const Vector2i& p) { SDL_WarpMouseGlobal(static_cast<float>(p.x), static_cast<float>(p.y)); }
void Mouse::setPosition(const Vector2i& p, const Window& rel) { SDL_WarpMouseInWindow(rel.getSdlWindow(), static_cast<float>(p.x), static_cast<float>(p.y)); }

// ---------------------------------------------------------------- Event routing
//
// SDL has one global event queue, but the game runs several windows with their
// own polling loops (main game, minimap, every dialog). Polling SDL directly
// from each loop let one loop consume another window's events and interpret
// their coordinates as its own. Pull every pending SDL event once, then hand
// each loop only the events that belong to its window.

namespace {
using SdlWindowID = SDL_WindowID;

struct EventRouter {
	std::map<SdlWindowID, std::deque<Event>> byWindow;
};

EventRouter& eventRouter() {
	static EventRouter* router = new EventRouter();
	return *router;
}

bool translateSdlEvent(const SDL_Event& e, Event& event) {
	switch(e.type) {
		case SDL_EVENT_QUIT:
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			event.type = Event::Closed;
			return true;
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
			event.type = Event::Resized;
			event.size.width = e.window.data1;
			event.size.height = e.window.data2;
			return true;
		case SDL_EVENT_WINDOW_FOCUS_GAINED: event.type = Event::GainedFocus; return true;
		case SDL_EVENT_WINDOW_FOCUS_LOST: event.type = Event::LostFocus; return true;
		case SDL_EVENT_WINDOW_MOUSE_ENTER: event.type = Event::MouseEntered; return true;
		case SDL_EVENT_WINDOW_MOUSE_LEAVE: event.type = Event::MouseLeft; return true;
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
			event.type = e.type == SDL_EVENT_KEY_DOWN ? Event::KeyPressed : Event::KeyReleased;
			event.key.code = priv::keyFromSdl(e.key.key);
			event.key.alt = (e.key.mod & SDL_KMOD_ALT) != 0;
			event.key.control = (e.key.mod & SDL_KMOD_CTRL) != 0;
			event.key.shift = (e.key.mod & SDL_KMOD_SHIFT) != 0;
			event.key.system = (e.key.mod & SDL_KMOD_GUI) != 0;
			return true;
		case SDL_EVENT_TEXT_INPUT: {
			event.type = Event::TextEntered;
			const unsigned char* s = reinterpret_cast<const unsigned char*>(e.text.text);
			Uint32 cp = 0;
			if(s[0] < 0x80) cp = s[0];
			else if((s[0] & 0xE0) == 0xC0) cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
			else if((s[0] & 0xF0) == 0xE0) cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
			else cp = ((s[0] & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
			event.text.unicode = cp;
			return true;
		}
		case SDL_EVENT_MOUSE_MOTION:
			event.type = Event::MouseMoved;
			event.mouseMove.x = static_cast<int>(e.motion.x);
			event.mouseMove.y = static_cast<int>(e.motion.y);
			return true;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			event.type = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? Event::MouseButtonPressed : Event::MouseButtonReleased;
			event.mouseButton.button = sdlToUiButton(e.button.button);
			event.mouseButton.x = static_cast<int>(e.button.x);
			event.mouseButton.y = static_cast<int>(e.button.y);
			return true;
		case SDL_EVENT_MOUSE_WHEEL:
			event.type = Event::MouseWheelMoved;
			event.mouseWheel.delta = static_cast<int>(e.wheel.y);
			event.mouseWheel.x = static_cast<int>(e.wheel.mouse_x);
			event.mouseWheel.y = static_cast<int>(e.wheel.mouse_y);
			return true;
		default:
			return false;
	}
}

SdlWindowID sdlEventWindowID(const SDL_Event& e) {
	switch(e.type) {
		case SDL_EVENT_KEY_DOWN:
		case SDL_EVENT_KEY_UP:
			return e.key.windowID;
		case SDL_EVENT_TEXT_INPUT:
			return e.text.windowID;
		case SDL_EVENT_MOUSE_MOTION:
			return e.motion.windowID;
		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			return e.button.windowID;
		case SDL_EVENT_MOUSE_WHEEL:
			return e.wheel.windowID;
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		case SDL_EVENT_WINDOW_RESIZED:
		case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
		case SDL_EVENT_WINDOW_FOCUS_GAINED:
		case SDL_EVENT_WINDOW_FOCUS_LOST:
		case SDL_EVENT_WINDOW_MOUSE_ENTER:
		case SDL_EVENT_WINDOW_MOUSE_LEAVE:
			return e.window.windowID;
		default:
			return 0;
	}
}

std::vector<SDL_Window*>& modalWindows() {
	static std::vector<SDL_Window*>* stack = new std::vector<SDL_Window*>();
	return *stack;
}

SDL_Window* topModalWindow() {
	auto& stack = modalWindows();
	return stack.empty() ? nullptr : stack.back();
}

void pumpSdlEvents() {
	SDL_Event e;
	while(SDL_PollEvent(&e)) {
		// The one SDL event pump is also the one place ImGui sees raw events.
		boe::gfx::imgui_layer::process_event(e);
		Event event;
		if(!translateSdlEvent(e, event)) continue;
		if(e.type == SDL_EVENT_QUIT) {
			// App quit is not tied to a window. Deliver it to every live window
			// so a dialog can't swallow it before the game loop sees it.
			for(auto& entry : eventRouter().byWindow) entry.second.push_back(event);
			continue;
		}
		SdlWindowID id = sdlEventWindowID(e);
		switch(e.type) {
			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
			case SDL_EVENT_TEXT_INPUT:
				// A modal dialog owns the keyboard even if the OS reports a
				// different window as focused.
				if(SDL_Window* modal = topModalWindow())
					id = SDL_GetWindowID(modal);
				break;
			default:
				break;
		}
		if(id != 0) eventRouter().byWindow[id].push_back(event);
	}
}

void discardEventsForWindow(SdlWindowID id) {
	if(id != 0) eventRouter().byWindow.erase(id);
}

bool isInputEvent(Event::EventType type) {
	switch(type) {
		case Event::KeyPressed:
		case Event::KeyReleased:
		case Event::TextEntered:
		case Event::MouseMoved:
		case Event::MouseButtonPressed:
		case Event::MouseButtonReleased:
		case Event::MouseWheelMoved:
		case Event::MouseWheelScrolled:
			return true;
		default:
			return false;
	}
}

void discardInputEvents(SdlWindowID keep) {
	// Pull anything still sitting in SDL's global queue first, so it is
	// discarded too rather than being delivered later.
	pumpSdlEvents();
	for(auto& entry : eventRouter().byWindow) {
		if(entry.first == keep) continue;
		auto& queue = entry.second;
		queue.erase(std::remove_if(queue.begin(), queue.end(), [](const Event& ev) {
			return isInputEvent(ev.type);
		}), queue.end());
	}
}

bool popEventForWindow(SdlWindowID id, Event& event) {
	if(id == 0) return false;
	auto it = eventRouter().byWindow.find(id);
	if(it == eventRouter().byWindow.end() || it->second.empty()) return false;
	event = std::move(it->second.front());
	it->second.pop_front();
	return true;
}
} // namespace

void priv::discardInputEventsExcept(SDL_Window* keep) {
	discardInputEvents(keep ? SDL_GetWindowID(keep) : 0);
}

void priv::discardAllInputEvents() {
	discardInputEvents(0);
}

void priv::pushModal(SDL_Window* window) {
	if(window) modalWindows().push_back(window);
}

void priv::popModal(SDL_Window* window) {
	auto& stack = modalWindows();
	if(stack.empty()) return;
	if(stack.back() == window) {
		stack.pop_back();
		return;
	}
	// Defensive: remove the most recent matching entry if unwinding happened
	// out of order.
	auto it = std::find(stack.rbegin(), stack.rend(), window);
	if(it != stack.rend()) stack.erase(std::next(it).base());
}

SDL_Window* priv::topModal() {
	return topModalWindow();
}

Window::Window() = default;
Window::Window(VideoMode mode, const String& title, Uint32 style, const ContextSettings& settings) { create(mode, title, style, settings); }
Window::Window(WindowHandle) {}
// Go through close() so the renderer is unregistered (and its cached textures
// dropped) before SDL destroys it.
Window::~Window() { close(); }

void Window::create(VideoMode mode, const String& title, Uint32 style, const ContextSettings&) {
	if(std::getenv("BOE_DEBUG_RENDER")) std::fprintf(stderr, "WINDOW create %ux%u '%s' style=%u\n", mode.width, mode.height, utf8Str(title).c_str(), style);
	if(window) close();
	SDL_Init(SDL_INIT_VIDEO);
	// HiDPI: the backing store is denser than the window's logical size on
	// Retina displays. Layout, input and every view stay in logical units
	// (getSize()); RenderWindow::getDeviceSize() is the only thing that reports
	// pixels, and applyView() maps logical units onto them. Anything that talks
	// to SDL about pixels (clip rects, viewports) must go through getPixelRatio().
	// BOE_NO_HIDPI=1 forces a 1x backing store. It exists so visual A/B can
	// compare the same build with and without HiDPI (downsample the HiDPI
	// capture and diff), and as an escape hatch if a driver misbehaves.
	SDL_WindowFlags flags = 0;
	if(!std::getenv("BOE_NO_HIDPI")) flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	if(style & Style::Resize) flags |= SDL_WINDOW_RESIZABLE;
	if(style & Style::Fullscreen) flags |= SDL_WINDOW_FULLSCREEN;
	if(style & Style::Hidden) flags |= SDL_WINDOW_HIDDEN;
	if(style == Style::None) flags |= SDL_WINDOW_BORDERLESS;
	window = SDL_CreateWindow(utf8Str(title).c_str(), static_cast<int>(mode.width), static_cast<int>(mode.height), flags);
	if(!window) return;
	// Hidden windows are test probes. On macOS, creating the default (Metal)
	// renderer for a hidden window still flashes it on screen: the NSView gets
	// a CAMetalLayer and SDL shows the view to make it current. The software
	// renderer needs no GPU surface, so it stays truly invisible.
	renderer = SDL_CreateRenderer(window, (style & Style::Hidden) ? "software" : nullptr);
	if(!renderer) return;
	priv::registerRenderer(renderer);
	SDL_SetRenderClipRect(renderer, nullptr);
	SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
	if(!priv::mainRenderer() || !priv::isRendererAlive(priv::mainRenderer())) priv::setMainRenderer(renderer);
	// Dear ImGui is attached to the first real application window. Hidden test
	// probes deliberately stay invisible and get no overlay.
	if(!(style & Style::Hidden) && !boe::gfx::imgui_layer::ready())
		boe::gfx::imgui_layer::init(window, renderer);
	if(std::getenv("BOE_DEBUG_RENDER")) {
		int lw = 0, lh = 0, pw = 0, ph = 0;
		SDL_GetWindowSize(window, &lw, &lh);
		SDL_GetWindowSizeInPixels(window, &pw, &ph);
		std::fprintf(stderr, "WINDOW hiDPI logical=%dx%d device=%dx%d density=%g\n",
			lw, lh, pw, ph, SDL_GetWindowPixelDensity(window));
	}
}

void Window::close() {
	SdlWindowID id = window ? SDL_GetWindowID(window) : 0;
	if(renderer) {
		if(boe::gfx::imgui_layer::ready() && boe::gfx::imgui_layer::window() == window)
			boe::gfx::imgui_layer::shutdown();
		if(priv::mainRenderer() == renderer) priv::setMainRenderer(nullptr);
		priv::unregisterRenderer(renderer);
		SDL_DestroyRenderer(renderer);
		renderer = nullptr;
	}
	if(window) { SDL_DestroyWindow(window); window = nullptr; }
	discardEventsForWindow(id);
}

bool Window::pollEvent(Event& event) {
	if(!window) return false;
	SdlWindowID id = SDL_GetWindowID(window);
	if(popEventForWindow(id, event)) return true;
	pumpSdlEvents();
	return popEventForWindow(id, event);
}

bool Window::waitEvent(Event& event) {
	while(!pollEvent(event)) SDL_Delay(1);
	return true;
}

void Window::setActive(bool) { if(renderer) SDL_SetRenderTarget(renderer, nullptr); }
void Window::setVisible(bool visible) { if(window) { if(visible) SDL_ShowWindow(window); else SDL_HideWindow(window); } }
void Window::setPosition(const Vector2i& p) { windowPosition = p; if(window) SDL_SetWindowPosition(window, p.x, p.y); }
Vector2i Window::getPosition() const { int x = 0, y = 0; if(window) SDL_GetWindowPosition(window, &x, &y); return Vector2i{x, y}; }
void Window::setTitle(const String& title) { if(window) SDL_SetWindowTitle(window, utf8Str(title).c_str()); }
void Window::setIcon(unsigned w, unsigned h, const Uint8* pixels) {
	if(!window || !pixels) return;
	SDL_Surface* s = SDL_CreateSurface(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGBA32);
	if(!s) return;
	std::memcpy(s->pixels, pixels, static_cast<size_t>(w) * h * 4);
	SDL_SetWindowIcon(window, s);
	SDL_DestroySurface(s);
}
void Window::setFramerateLimit(unsigned limit) { frameLimit = limit; }
void Window::setVerticalSyncEnabled(bool enabled) { if(renderer) SDL_SetRenderVSync(renderer, enabled ? 1 : 0); }
void Window::setKeyRepeatEnabled(bool) {}
void Window::setMouseCursorVisible(bool visible) { SDL_ShowCursor(); if(!visible) SDL_HideCursor(); }
WindowHandle Window::getSystemHandle() const {
	if(!window) return nullptr;
	SDL_PropertiesID props = SDL_GetWindowProperties(window);
#if defined(__APPLE__)
	return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
#elif defined(_WIN32)
	return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
	return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, nullptr);
#endif
}
Vector2u Window::getSize() const {
	// SDL3 semantics: the window size in logical units (points on macOS),
	// independent of the HiDPI backing store. This is the coordinate space all
	// layout and input use.
	int w = 0, h = 0;
	if(window) SDL_GetWindowSize(window, &w, &h);
	return Vector2u{static_cast<unsigned>(w), static_cast<unsigned>(h)};
}

Vector2u RenderWindow::getDeviceSize() const {
	int w = 0, h = 0;
	if(const_cast<RenderWindow*>(this)->getSdlWindow())
		SDL_GetWindowSizeInPixels(const_cast<RenderWindow*>(this)->getSdlWindow(), &w, &h);
	if(w <= 0 || h <= 0) return Window::getSize();
	return Vector2u{static_cast<unsigned>(w), static_cast<unsigned>(h)};
}

float RenderWindow::getPixelRatio() const {
	Vector2u logical = Window::getSize();
	Vector2u device = getDeviceSize();
	if(logical.x == 0) return 1.0f;
	return static_cast<float>(device.x) / static_cast<float>(logical.x);
}
void Window::display() {
	if(!renderer) return;
	// Dear ImGui is a final overlay: render its pending frame before capture
	// and before the present, so screenshots include it.
	if(boe::gfx::imgui_layer::ready() && boe::gfx::imgui_layer::renderer() == renderer && boe::gfx::imgui_layer::has_pending_frame())
		boe::gfx::imgui_layer::render_pending(renderer);
	const char* shot = std::getenv("BOE_SCREENSHOT");
	if(shot && priv::mainRenderer() == renderer) {
		static int frame = 0;
		++frame;
		int target = 1;
		const char* f = std::getenv("BOE_SCREENSHOT_FRAME");
		if(f) target = std::atoi(f);
		const char* every = std::getenv("BOE_SCREENSHOT_EVERY");
		if(every || frame == target) {
			// Read the full drawable: reset the view first, otherwise
			// SDL_RenderReadPixels covers the current viewport scaled up.
			SDL_SetRenderViewport(renderer, nullptr);
			SDL_SetRenderScale(renderer, 1.0f, 1.0f);
			SDL_SetRenderClipRect(renderer, nullptr);
			SDL_Surface* surf = SDL_RenderReadPixels(renderer, nullptr);
			if(surf) {
				std::string path = every ? (std::string(every) + "-" + std::to_string(frame) + ".png") : shot;
				IMG_SavePNG(surf, path.c_str());
				SDL_DestroySurface(surf);
			}
		}
	}
	if(window && priv::mainRenderer() == renderer) {
		// Capture the game window at the requested action index. Dialogs own
		// separate windows and present at their own pace, so capturing them at
		// an action index would make the set of frames depend on timing; the
		// game window is also the surface that ends up in front of the player
		// (and, once dialogs are composited, the one that contains everything).
		if(pending_capture_tag) {
			capture_window(renderer, window, "main", true);
			pending_capture_tag = nullptr;
		}
	} else if(window && std::getenv("BOE_SHOT_DIALOGS")) {
		// Opt-in: capture every dialog frame in presentation order. Order is
		// deterministic (a replay opens the same dialogs in the same order),
		// which is what makes dialog rendering diffable even without a display.
		capture_window(renderer, window, nullptr, false);
	}
	SDL_RenderPresent(renderer);
}

RenderWindow::RenderWindow() = default;
RenderWindow::RenderWindow(VideoMode mode, const String& title, Uint32 style, const ContextSettings& settings) { create(mode, title, style, settings); }
RenderWindow::RenderWindow(WindowHandle) {}
RenderWindow::~RenderWindow() = default;

void RenderWindow::refreshDefaultView() { Vector2u s = getSize(); defaultView.reset(FloatRect{0, 0, static_cast<float>(s.x), static_cast<float>(s.y)}); currentView = defaultView; }
bool RenderWindow::setActive(bool active) { if(renderer) { SDL_SetRenderTarget(renderer, nullptr); applyStoredScissor(renderer); } if(active) applyView(); return true; }
void RenderWindow::applyView() { if(renderer) priv::applyViewToRenderer(renderer, currentView, getDeviceSize()); }
View RenderWindow::getDeviceView() const {
	Vector2u device = getDeviceSize();
	View view;
	view.reset(FloatRect(0, 0, static_cast<float>(device.x), static_cast<float>(device.y)));
	return view;
}
void RenderWindow::clear(const Color& color) { if(!renderer) return; SDL_SetRenderTarget(renderer, nullptr); applyStoredScissor(renderer); applyView(); SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a); SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE); SDL_RenderClear(renderer); }
void RenderWindow::draw(const Drawable& d, const RenderStates& states) { if(renderer) { SDL_SetRenderTarget(renderer, nullptr); applyStoredScissor(renderer); applyView(); } d.draw(*this, states); }
void RenderWindow::draw(const Vertex* vertices, size_t count, PrimitiveType type, const RenderStates& states) { if(renderer) { SDL_SetRenderTarget(renderer, nullptr); applyStoredScissor(renderer); applyView(); SDL_SetRenderDrawBlendMode(renderer, priv::toSdlBlend(states.blendMode)); priv::drawVertices(renderer, vertices, count, type, states.transform, states.texture); } }
void RenderWindow::setScissor(const IntRect& rect) {
	scissorActive = true;
	scissorValue = rect;
	// storeWindowClip() is replayed onto the renderer when a render texture is
	// deactivated, so it must hold device pixels like SDL's own clip state.
	float ratio = getPixelRatio();
	IntRect device{
		static_cast<int>(rect.left * ratio), static_cast<int>(rect.top * ratio),
		static_cast<int>(rect.width * ratio), static_cast<int>(rect.height * ratio),
	};
	priv::storeWindowClip(renderer, true, device);
	if(renderer) { SDL_Rect r{device.left, device.top, device.width, device.height}; SDL_SetRenderClipRect(renderer, &r); }
}
void RenderWindow::clearScissor() {
	scissorActive = false;
	priv::storeWindowClip(renderer, false, IntRect{0, 0, 0, 0});
	if(renderer) SDL_SetRenderClipRect(renderer, nullptr);
}

} // namespace ui
