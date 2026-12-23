//
//  backend.hpp
//  BoE — active graphics backend accessor
//

#ifndef BOE_GFX_BACKEND_BACKEND_HPP
#define BOE_GFX_BACKEND_BACKEND_HPP

#include "gfx/backend/renderer.hpp"

namespace boe {
namespace gfx {

// Returns the active renderer. During the transition this is the SDL3
// implementation; once SDL3 reaches parity it will be the SDL3 implementation.
IRenderer& renderer();

// Set the active renderer. Passing nullptr resets to the default (SDL3).
void set_renderer(IRenderer* renderer);

} // namespace gfx
} // namespace boe

#endif
