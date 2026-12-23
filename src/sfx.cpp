/*
 *  sfx.cpp
 *  BoE
 *
 *  SDL3-backed sound playback. See sfx.hpp.
 *
 */

#include "sfx.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>

namespace sfx {

namespace {

// The mixer format. Every buffer is converted to this on load, and the
// audio stream converts it again to whatever the physical device wants.
constexpr SDL_AudioFormat mix_format = SDL_AUDIO_S16;
constexpr int mix_rate = 44100;
constexpr int mix_channels = 2;

struct Voice {
	std::vector<Sint16> samples; // interleaved, in mix format
	std::size_t pos = 0;
	unsigned long id = 0;
	bool active = false;
};

SDL_AudioStream* stream = nullptr;
std::vector<Voice> voices;
unsigned long next_voice_id = 1;
std::mutex voice_mutex;

void mix_callback(void*, SDL_AudioStream* out_stream, int additional_bytes, int) {
	if(additional_bytes <= 0) return;
	std::vector<Sint16> out(static_cast<std::size_t>(additional_bytes) / sizeof(Sint16), 0);
	{
		std::lock_guard<std::mutex> lock(voice_mutex);
		for(Voice& voice : voices) {
			if(!voice.active) continue;
			std::size_t remaining = voice.samples.size() - voice.pos;
			std::size_t wanted = out.size();
			std::size_t take = std::min(remaining, wanted);
			for(std::size_t i = 0; i < take; ++i) {
				int mixed = out[i] + voice.samples[voice.pos + i];
				if(mixed > 32767) mixed = 32767;
				else if(mixed < -32768) mixed = -32768;
				out[i] = static_cast<Sint16>(mixed);
			}
			voice.pos += take;
			if(voice.pos >= voice.samples.size()) voice.active = false;
		}
	}
	SDL_PutAudioStreamData(out_stream, out.data(), static_cast<int>(out.size() * sizeof(Sint16)));
}

// Automated runs (tests/replays) can be silenced with BOE_MUTE=1 or
// BOE_NO_SOUND=1. The mixer still runs at zero gain so sound-synchronized
// delays and "is this sound still playing" logic behave exactly as usual.
static bool output_muted() {
	static int state = -1;
	if(state < 0) {
		const char* env = std::getenv("BOE_MUTE");
		if(!env) env = std::getenv("BOE_NO_SOUND");
		state = (env && *env && std::string(env) != "0") ? 1 : 0;
	}
	return state == 1;
}

bool ensure_stream() {
	if(stream) return true;
	SDL_AudioSpec spec;
	spec.format = mix_format;
	spec.freq = mix_rate;
	spec.channels = mix_channels;
	// SDL3 audio needs its subsystem up before device streams can open.
	SDL_Init(SDL_INIT_AUDIO);
	stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, mix_callback, nullptr);
	if(!stream) {
		// No audio device; keep running with sound silently disabled.
		return false;
	}
	SDL_SetAudioStreamGain(stream, output_muted() ? 0.0f : 1.0f);
	SDL_ResumeAudioStreamDevice(stream);
	return true;
}

// Decode a wav file and convert it into the mix format.
bool decode_wav(const std::string& path, SoundBuffer& out) {
	SDL_AudioSpec src_spec;
	Uint8* data = nullptr;
	Uint32 len = 0;
	if(!SDL_LoadWAV(path.c_str(), &src_spec, &data, &len)) return false;

	SDL_AudioSpec dst_spec;
	dst_spec.format = mix_format;
	dst_spec.freq = mix_rate;
	dst_spec.channels = mix_channels;

	bool ok = false;
	SDL_AudioStream* converter = SDL_CreateAudioStream(&src_spec, &dst_spec);
	if(converter) {
		if(SDL_PutAudioStreamData(converter, data, static_cast<int>(len))) {
			SDL_FlushAudioStream(converter);
			int available = SDL_GetAudioStreamAvailable(converter);
			if(available > 0) {
				std::vector<Uint8> converted(static_cast<std::size_t>(available));
				int got = SDL_GetAudioStreamData(converter, converted.data(), available);
				if(got > 0) {
					out.samples.resize(static_cast<std::size_t>(got) / sizeof(Sint16));
					std::memcpy(out.samples.data(), converted.data(), static_cast<std::size_t>(got));
					out.frequency = mix_rate;
					out.channels = mix_channels;
					ok = true;
				}
			}
		}
		SDL_DestroyAudioStream(converter);
	}
	SDL_free(data);
	return ok;
}

} // namespace

bool SoundBuffer::saveToFile(const std::string& path) const {
	std::ofstream out(path, std::ios::binary);
	if(!out) return false;
	const std::uint32_t data_size = static_cast<std::uint32_t>(samples.size() * sizeof(Sint16));
	const std::uint32_t riff_size = 36 + data_size;
	auto write_u32 = [&out](std::uint32_t value) { out.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
	auto write_u16 = [&out](std::uint16_t value) { out.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
	out.write("RIFF", 4);
	write_u32(riff_size);
	out.write("WAVE", 4);
	out.write("fmt ", 4);
	write_u32(16);
	write_u16(1); // PCM
	write_u16(static_cast<std::uint16_t>(channels));
	write_u32(static_cast<std::uint32_t>(frequency));
	write_u32(static_cast<std::uint32_t>(frequency * channels * sizeof(Sint16)));
	write_u16(static_cast<std::uint16_t>(channels * sizeof(Sint16)));
	write_u16(16);
	out.write("data", 4);
	write_u32(data_size);
	out.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(data_size));
	return out.good();
}

bool SoundBuffer::loadFromFile(const std::string& path) {
	samples.clear();
	frequency = 0;
	channels = 0;
	return decode_wav(path, *this);
}

Sound::~Sound() { stop(); }

void Sound::setBuffer(const SoundBuffer& buffer) {
	stop();
	buffer_ = &buffer;
}

void Sound::play() {
	if(!buffer_ || !ensure_stream()) return;
	{
		std::lock_guard<std::mutex> lock(voice_mutex);
		// Playing restarts the sound, so drop this sound's old voice first.
		for(Voice& voice : voices) {
			if(voice.id == voice_) voice.active = false;
		}
		Voice voice;
		voice.samples = buffer_->samples;
		voice.pos = 0;
		voice.id = next_voice_id++;
		voice.active = true;
		voice_ = voice.id;
		has_voice_ = true;
		voices.push_back(std::move(voice));
	}
	// Resume outside the voice lock; the audio callback holds SDL's own device
	// lock while it runs, and it needs voice_mutex, so calling into SDL while
	// holding voice_mutex would deadlock.
	SDL_ResumeAudioStreamDevice(stream);
}

void Sound::stop() {
	if(!has_voice_) return;
	std::lock_guard<std::mutex> lock(voice_mutex);
	for(Voice& voice : voices) {
		if(voice.id == voice_) voice.active = false;
	}
	has_voice_ = false;
}

bool Sound::playing() const {
	if(!has_voice_ || !stream) return false;
	std::lock_guard<std::mutex> lock(voice_mutex);
	for(const Voice& voice : voices) {
		if(voice.id == voice_ && voice.active) return true;
	}
	return false;
}

void init() {
	// Open the audio device up front. It used to open lazily on the first play,
	// which put the device-open cost (and its first-buffer latency) on whatever
	// sound happened first - often the combat-start sound, right where the game
	// is already busy. Failing to open is harmless: playback stays silent.
	ensure_stream();
}

void shutdown() {
	SDL_AudioStream* old = nullptr;
	{
		std::lock_guard<std::mutex> lock(voice_mutex);
		voices.clear();
		old = stream;
		stream = nullptr;
	}
	if(old) SDL_DestroyAudioStream(old);
}

} // namespace sfx
