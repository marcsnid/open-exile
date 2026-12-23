//
//  backend.cpp
//  BoE — active graphics backend
//

#include "gfx/backend/backend.hpp"
#include "gfx/backend/compat/compat_renderer.hpp"

namespace boe {
namespace gfx {

namespace {
CompatRenderer default_renderer;
IRenderer* active_renderer = &default_renderer;
} // namespace

IRenderer& renderer() {
	return *active_renderer;
}

void set_renderer(IRenderer* renderer) {
	active_renderer = renderer ? renderer : &default_renderer;
}

} // namespace gfx
} // namespace boe
