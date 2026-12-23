/*
 *  soundtool.cpp
 *  BoE
 *
 *  Created by Celtic Minstrel on 16/04/09.
 *
 */
#include "sounds.hpp"

#include <cmath>
#include <cstdio>
#include <sstream>
#include <iostream>
#include <memory>
#include <unordered_set>
#include <unordered_map>

#include "fileio/resmgr/res_sound.hpp"
#include "mathutil.hpp"
#include "tools/prefs.hpp"

struct SoundChannel {
	sfx::Sound player;
	std::shared_ptr<const sfx::SoundBuffer> sound;
	void play(const std::shared_ptr<const sfx::SoundBuffer> what) {
		sound = what;
		player.setBuffer(*what);
		player.play();
	}
	bool isPlaying() const {
		return player.playing();
	}
	void reset() {
		player.stop();
		sound.reset();
	}
	void init() {
		player = sfx::Sound();
	}
};

SoundChannel chan[4];
const int numchannel = 4;
int channel;
short snd_played[4];

short last_played;
short store_last_sound_played;

bool sound_going(snd_num_t which_s) {
	for(short i = 0; i < 4; i++)
		if(snd_played[i] == which_s)
			return chan[i].isPlaying();
	return false;
}

std::string sound_to_fname(snd_num_t snd_num) {
	std::ostringstream sout;
	sout << "SND" << snd_num;
	return sout.str();
}

static void exit_snd_tool() {
	for(auto& ch : chan) ch.reset();
	sfx::shutdown();
	ResMgr::sounds.drain();
}

void init_snd_tool(){
	for(auto& ch : chan) ch.init();
	sfx::init();
	atexit(exit_snd_tool);
}

// Duration of a decoded sound, so callers can pace an effect to the audio
// without blocking on it.
static ui::Time buffer_duration(const sfx::SoundBuffer& buffer) {
	if(buffer.channels <= 0 || buffer.frequency <= 0) return ui::Time();
	auto frames = buffer.samples.size() / static_cast<std::size_t>(buffer.channels);
	return ui::microseconds(static_cast<ui::Int64>(1000000.0 * frames / buffer.frequency));
}

ui::Time play_sound(snd_num_t which, ui::Time delay, bool force) { // if which < 0, play asynch
	// Playback is fire-and-forget: the main loop must keep pumping events and
	// drawing, so this never waits for the sound to finish. Historically this
	// spun on `while(chan[channel].isPlaying())`, which froze the whole game for
	// the duration of the sound (the combat-start sound is three seconds long).
	// Callers that genuinely need to wait for a sound poll sound_going() once per
	// frame (see the startup splash loops) instead of blocking in here.
	std::shared_ptr<const sfx::SoundBuffer> sndhandle;
	if(!force && !get_bool_pref("PlaySounds", true)) {
		(void)delay;
		return ui::Time();
	}
	
	std::string sndname = sound_to_fname(abs(which));
	
	if(abs(which) >= 100 && !ResMgr::sounds.have(sndname)) {
		std::cerr << "Error: Sound #" << abs(which) << " does not exist." << std::endl;
		return ui::Time();
	}
	
	channel++;
	
	if(channel >= numchannel) channel = 0;
	
	// Retriggering a sound that is already playing would stack copies on top of
	// each other; the old blocking wait made that impossible by accident.
	if(!sound_going(abs(which)))
		sndhandle = &ResMgr::sounds.get(sndname);
	
 	if(sndhandle) {
		chan[channel].play(sndhandle);
		snd_played[channel] = abs(which);
		return buffer_duration(*sndhandle);
	}
	return ui::Time();
}

void one_sound(snd_num_t which) {
	if(which == last_played)
		return;
	play_sound(which);
	last_played = which;
}

void play_sound(std::string sndname) {
	// Plays a sound by its resource name rather than numeric id, so data-driven
	// game profiles can ship their own audio. Fails silently if the resource
	// is missing (e.g. a profile declares music that isn't installed).
	if(!get_bool_pref("PlaySounds", true)) return;
	if(!ResMgr::sounds.have(sndname)) return;
	
	channel++;
	if(channel >= numchannel) channel = 0;
	
	auto sndhandle = &ResMgr::sounds.get(sndname);
	chan[channel].play(sndhandle);
	snd_played[channel] = -1;
}

void clear_sound_memory(){
	last_played = 100;
}

