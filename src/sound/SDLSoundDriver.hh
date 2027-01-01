// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef SDLSOUNDDRIVER_HH
#define SDLSOUNDDRIVER_HH

#include "SoundDriver.hh"

#include "SDLSurfacePtr.hh"

#include <SDL3/SDL.h>

#include <atomic>
#include <cstdint>

namespace openmsx {

class Reactor;

class SDLSoundDriver final : public SoundDriver
{
public:
	SDLSoundDriver(Reactor& reactor, unsigned wantedFreq, unsigned samples);
	SDLSoundDriver(const SDLSoundDriver&) = delete;
	SDLSoundDriver(SDLSoundDriver&&) = delete;
	SDLSoundDriver& operator=(const SDLSoundDriver&) = delete;
	SDLSoundDriver& operator=(SDLSoundDriver&&) = delete;
	~SDLSoundDriver() override;

	void mute() override;
	void unmute() override;

	[[nodiscard]] unsigned getFrequency() const override;
	[[nodiscard]] unsigned getSamples() const override;

	void uploadBuffer(std::span<const StereoFloat> buffer) override;
	[[nodiscard]] std::optional<double> getQueuedDuration() const override;

private:
	void reInit();
	[[nodiscard]] unsigned getQueued() const;
	static void pullCallback(void* userdata, SDL_AudioStream* strm,
	                         int additionalAmount, int totalAmount);

private:
	Reactor& reactor;
	SDL_AudioStream* stream;
	unsigned frequency;
	unsigned fragmentSize;
	unsigned maxQueued; // don't queue more than this many sample frames in the stream
	bool muted = true;

	// The moment the sound device last took data from the stream (a
	// 'pull'), and how many sample frames it took. Written by the audio
	// thread of SDL, read by the main thread. These two aren't updated
	// together, that's fine: they're only used for an estimate.
	std::atomic<uint64_t> lastPullTime = 0; // Timer::getTime(), 0 means 'no pull yet'
	std::atomic<unsigned> lastPullFrames = 0;
	[[no_unique_address]] SDLSubSystemInitializer<SDL_INIT_AUDIO> audioInitializer;
};

} // namespace openmsx

#endif
