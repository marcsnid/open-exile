//
//  tiling.hpp
//  BoE
//
//  Created by Celtic Minstrel on 17-04-14.
//
//

#ifndef BoE_TILING_HPP
#define BoE_TILING_HPP

#include <ui/Graphics/Texture.hpp>
#include <ui/Graphics/RenderTarget.hpp>
#include "location.hpp"

struct tessel_ref_t {
	int key;
};

bool operator==(const tessel_ref_t& a, const tessel_ref_t& b);

void init_tiling();
tessel_ref_t prepareForTiling(ui::Texture& srcImg, rectangle srcRect);
void tileImage(ui::RenderTarget& target, rectangle area, tessel_ref_t tessel, ui::BlendMode mode = ui::BlendNone);
void tileImage(ui::RenderWindow& target, class Region& rgn, tessel_ref_t tessel, ui::BlendMode mode = ui::BlendNone);

extern tessel_ref_t bg[];

#endif
