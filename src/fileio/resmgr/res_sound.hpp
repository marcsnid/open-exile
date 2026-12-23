/*
 *  restypes.h
 *  BoE
 *
 *  Created by Celtic Minstrel on 10-08-25.
 *
 */

#ifndef BOE_RES_SOUND_HPP
#define BOE_RES_SOUND_HPP

#include "sfx.hpp"
#include "resmgr.hpp"

using SoundRsrc = ResMgr::cPointer<sfx::SoundBuffer>;

namespace ResMgr {
	extern cPool<sfx::SoundBuffer> sounds;
}

#endif
