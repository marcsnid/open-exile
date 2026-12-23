/*
 *  soundtool.h
 *  BoE
 *
 *  Created by Celtic Minstrel on 16/04/09.
 *
 */

#ifndef _SOUNDTOOL_H
#define _SOUNDTOOL_H

#include <ui/System.hpp>
#include "sfx.hpp"
#include <string>

void init_snd_tool();
bool sound_going(snd_num_t which_s);
/// Starts `which` without blocking. Returns how long the sound will play for
/// (ui::Time()), so callers can pace an effect to it via wait_frames().
ui::Time play_sound(snd_num_t which, ui::Time delay = ui::Time(), bool force = false);
void play_sound(std::string sndname); // by resource name; data-driven game audio
inline void force_play_sound(snd_num_t which, ui::Time delay = ui::Time()) { play_sound(which, delay, true); }
void one_sound(snd_num_t which);
std::string sound_to_fname(snd_num_t snd_num);

void clear_sound_memory();

#endif
