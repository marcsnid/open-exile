/*
 *  sfx.hpp
 *  BoE
 *
 *  SDL3-backed sound playback. Replaces the SDL3 audio types: sounds are
 *  decoded WAVs and played through one shared audio stream with a small
 *  software mixer.
 *
 */

#ifndef BOE_SFX_HPP
#define BOE_SFX_HPP

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>
#include <vector>

namespace sfx {

// A decoded sound. Samples are pre-converted to the mix format (16-bit
// stereo at the mixer rate) so playback never has to resample per voice.
class SoundBuffer {
public:
	SoundBuffer() = default;

	bool loadFromFile(const std::string& path);
	bool loadFromFile(const char* path) { return loadFromFile(std::string(path)); }
	bool saveToFile(const std::string& path) const;

	bool isValid() const { return !samples.empty(); }

	int frequency = 0;
	int channels = 0;
	std::vector<Sint16> samples;
};

// One playable voice. Playing a Sound restarts it; two Sounds can share a
// buffer and overlap each other.
class Sound {
public:
	Sound() = default;
	~Sound();

	void setBuffer(const SoundBuffer& buffer);
	void play();
	void stop();
	bool playing() const;

private:
	const SoundBuffer* buffer_ = nullptr;
	unsigned long voice_ = 0;
	bool has_voice_ = false;
};

// Opens the audio device on first use and tears it down. Called by the
// sound tool's init/exit hooks.
void init();
void shutdown();

} // namespace sfx

#endif
