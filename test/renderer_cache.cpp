//
//  renderer_cache.cpp
//  BoE
//
//  Regression tests for the compat renderer's per-renderer texture caches.
//
//  Dialogs create and destroy their own SDL renderers. Global textures (button
//  graphics, tile tessels, cached text) survive across those dialogs and cache
//  one native texture per renderer, keyed by the raw SDL_Renderer* pointer.
//  SDL frees all textures created on a renderer when it dies, and it can hand
//  a new renderer the same address, so those cache entries must be dropped
//  when the renderer is unregistered. Otherwise a new dialog would be served
//  destroyed textures: random black/white/garbage backgrounds and buttons.
//

#include "catch.hpp"
#include "gfx/compat/ui.hpp"

namespace {

struct SoftwareRenderer {
	SDL_Surface* surface = nullptr;
	SDL_Renderer* renderer = nullptr;

	SoftwareRenderer() {
		surface = SDL_CreateSurface(64, 64, SDL_PIXELFORMAT_RGBA32);
		if(surface) renderer = SDL_CreateSoftwareRenderer(surface);
	}
	~SoftwareRenderer() {
		if(renderer) SDL_DestroyRenderer(renderer);
		if(surface) SDL_DestroySurface(surface);
	}
};

} // namespace

TEST_CASE("Unregistering a renderer drops its cached textures") {
	SoftwareRenderer sw;
	REQUIRE(sw.renderer);
	ui::priv::registerRenderer(sw.renderer);

	ui::Texture tex;
	REQUIRE(tex.create(8, 8));
	REQUIRE(tex.getNativeTexture(sw.renderer) != nullptr);
	CHECK(ui::priv::textureCacheEntries(sw.renderer) == 1);

	// This is what Window::close() does before SDL_DestroyRenderer().
	ui::priv::unregisterRenderer(sw.renderer);

	// The native texture belonged to the dying renderer; the cache entry must
	// be gone so a future renderer at the same address recreates it instead of
	// receiving a destroyed handle.
	CHECK(ui::priv::textureCacheEntries(sw.renderer) == 0);
}

TEST_CASE("Textures re-create their native handle after renderer changes") {
	SoftwareRenderer first;
	REQUIRE(first.renderer);
	ui::priv::registerRenderer(first.renderer);

	ui::Texture tex;
	REQUIRE(tex.create(8, 8));
	SDL_Texture* original = tex.getNativeTexture(first.renderer);
	REQUIRE(original != nullptr);

	// Simulate the dialog create/close churn: the renderer goes away and a new
	// one is registered. The texture object stays alive throughout.
	ui::priv::unregisterRenderer(first.renderer);
	SDL_DestroyRenderer(first.renderer);
	first.renderer = nullptr;

	SoftwareRenderer second;
	REQUIRE(second.renderer);
	ui::priv::registerRenderer(second.renderer);

	REQUIRE(ui::priv::textureCacheEntries(second.renderer) == 0);
	SDL_Texture* recreated = tex.getNativeTexture(second.renderer);
	REQUIRE(recreated != nullptr);
	CHECK(ui::priv::textureCacheEntries(second.renderer) == 1);
}

TEST_CASE("Texture copies keep the shared cache purgeable") {
	SoftwareRenderer sw;
	REQUIRE(sw.renderer);
	ui::priv::registerRenderer(sw.renderer);

	ui::Texture copy;
	{
		ui::Texture tex;
		REQUIRE(tex.create(8, 8));
		copy = tex;
		REQUIRE(copy.getNativeTexture(sw.renderer) != nullptr);
	}
	// The original is gone but the copy still aliases the same cache; it must
	// still be tracked, otherwise a destroyed renderer would leave stale
	// handles in it.
	REQUIRE(copy.getNativeTexture(sw.renderer) != nullptr);
	CHECK(ui::priv::textureCacheEntries(sw.renderer) == 1);

	ui::priv::unregisterRenderer(sw.renderer);
	CHECK(ui::priv::textureCacheEntries(sw.renderer) == 0);
}
