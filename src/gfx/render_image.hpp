/*
 *  graphtool.h
 *  BoE
 *
 *  Created by Celtic Minstrel on 16/04/09.
 *
 */

#ifndef GRAPHTOOL_H
#define GRAPHTOOL_H

#include <string>
#include <memory>
#include <vector>
#include <functional>
#include <filesystem>
#include <ui/Graphics.hpp>
#include "location.hpp"
#include "dialogxml/widgets/pictypes.hpp"
#include "gfx/render_shapes.hpp"

void init_shaders();
void rect_draw_some_item(ui::RenderTarget& targ_gworld,rectangle targ_rect);
void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::BlendMode mode = ui::BlendNone,ui::Color colour = Colours::WHITE);
void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,rectangle in_frame,ui::BlendMode mode = ui::BlendNone,ui::Color colour = Colours::WHITE);
void rect_draw_some_item(ui::RenderTexture& src_render_gworld,rectangle src_rect,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::BlendMode mode = ui::BlendNone,ui::Color colour = Colours::WHITE);
void rect_draw_some_item(const ui::Texture& src_gworld,rectangle src_rect,const ui::Texture& mask_gworld,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::Color colour = Colours::WHITE);
void rect_draw_some_item(ui::RenderTexture& src_render_gworld,rectangle src_rect,const ui::Texture& mask_gworld,ui::RenderTarget& targ_gworld,rectangle targ_rect,ui::Color colour = Colours::WHITE);
/// Draw a render texture 1:1 at a device-space offset, including any
/// scale-aware text stored while it was being rendered. The destination view
/// must be the identity view (no offset/scale). Used by the composited dialog
/// host to place a dialog inside the main window without a second view offset.
void draw_render_texture_at(ui::RenderTexture& src, ui::RenderTarget& dest, location offset);
void draw_splash(const ui::Texture& splash, ui::RenderTarget& targ, rectangle dest_rect);

void setActiveRenderTarget(ui::RenderTarget& where);

#endif
