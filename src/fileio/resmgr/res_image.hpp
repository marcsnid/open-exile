/*
 *  restypes.h
 *  BoE
 *
 *  Created by Celtic Minstrel on 10-08-25.
 *
 */

#ifndef BOE_RES_IMAGE_HPP
#define BOE_RES_IMAGE_HPP

#include <ui/Graphics.hpp>
#include "resmgr.hpp"

using ImageRsrc = ResMgr::cPointer<ui::Texture>;

namespace ResMgr {
	extern cPool<ui::Texture> graphics;
}

#endif
