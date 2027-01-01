// SPDX-License-Identifier: GPL-2.0-or-later
#include "SDLSoundDriver.hh"

#include "MSXMixer.hh"
#include "Mixer.hh"

#include "GlobalSettings.hh"
#include "MSXException.hh"
#include "MSXMotherBoard.hh"
#include "Reactor.hh"
#include "ThrottleManager.hh"
#include "Timer.hh"

#include "narrow.hh"

#include <algorithm>
#include <bit>
#include <string>

namespace openmsx {

SDLSoundDriver::SDLSoundDriver(Reactor& reactor_,
                               unsigned wantedFreq, unsigned wantedSamples)
	: reactor(reactor_)
{
	auto wantedFrames = std::bit_ceil(wantedSamples);
	// The size of the device buffer (in sample frames). SDL may not
	// (exactly) honor this on all platforms.
	SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, std::to_string(wantedFrames).c_str());

	SDL_AudioSpec spec;
	spec.format   = SDL_AUDIO_F32;
	spec.channels = 2; // stereo
	spec.freq     = narrow<int>(wantedFreq);
	// The device starts paused. uploadBuffer() pushes the data into the
	// stream, SDL takes it from there whenever the device needs it (and
	// plays silence when there's not enough). SDL converts the data to the
	// format and frequency of the device, if needed.
	// The callback doesn't provide data, it only notes when the device
	// takes data, see getQueuedDuration().
	// With wantedFreq 0 (auto), SDL chooses the format (the one of the
	// device), and we produce the sound at that frequency: so that SDL
	// doesn't have to resample it (on top of the resampling we already do
	// from the frequencies of the sound chips).
	stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
	                                   wantedFreq ? &spec : nullptr,
	                                   pullCallback, this); // must be a static method
	if (!stream) {
		throw MSXException("Unable to open SDL audio: ", SDL_GetError());
	}
	if (wantedFreq == 0) {
		SDL_AudioSpec chosen;
		bool ok = SDL_GetAudioStreamFormat(stream, &chosen, nullptr);
		if (ok) {
			spec.freq = chosen.freq;
			ok = SDL_SetAudioStreamFormat(stream, &spec, nullptr);
		}
		if (!ok) {
			SDL_DestroyAudioStream(stream);
			throw MSXException("Unable to set SDL audio format: ", SDL_GetError());
		}
	}

	frequency = narrow<unsigned>(spec.freq);
	// Like with SDL2, base the amount of buffering on the 'samples'
	// setting, not on the actual device buffer: e.g. WASAPI on Windows uses
	// a much smaller device buffer (the period of the audio engine,
	// typically 10ms), but our buffer must still absorb the hiccups of the
	// main thread. A larger device buffer would add latency on top of ours.
	fragmentSize = wantedFrames;
	// Normally RealTime keeps the amount of queued sound at a much lower
	// level (see RealTime::internalSync()). This limit is only reached
	// when that doesn't work, e.g. because no frames are drawn.
	maxQueued = fragmentSize + frequency / 10; // one fragment + 100ms
	reInit();
}

SDLSoundDriver::~SDLSoundDriver()
{
	SDL_DestroyAudioStream(stream); // also closes the device
}

void SDLSoundDriver::reInit()
{
	SDL_ClearAudioStream(stream); // drop what is still queued
	lastPullTime = 0;
}

void SDLSoundDriver::mute()
{
	if (!muted) {
		muted = true;
		SDL_PauseAudioStreamDevice(stream);
	}
}

void SDLSoundDriver::unmute()
{
	if (muted) {
		muted = false;
		reInit();
		SDL_ResumeAudioStreamDevice(stream);
	}
}

unsigned SDLSoundDriver::getFrequency() const
{
	return frequency;
}

unsigned SDLSoundDriver::getSamples() const
{
	return fragmentSize;
}

void SDLSoundDriver::pullCallback(void* userdata, SDL_AudioStream* /*strm*/,
                                  int /*additionalAmount*/, int totalAmount)
{
	// Called (on the audio thread of SDL) right before the device takes
	// 'totalAmount' bytes from the stream. The sound is already in the
	// stream (or it's too late), so there's nothing to provide here.
	auto& self = *static_cast<SDLSoundDriver*>(userdata);
	self.lastPullFrames = narrow_cast<unsigned>(totalAmount) / unsigned(sizeof(StereoFloat));
	self.lastPullTime = Timer::getTime();
}

unsigned SDLSoundDriver::getQueued() const
{
	// The number of sample frames that are queued in the stream, so not
	// yet taken by the device. (This function is thread safe.)
	// SDL returns -1 on failure: then act as if nothing is queued, so that
	// we never keep waiting for a stream that doesn't work.
	return unsigned(std::max(0, SDL_GetAudioStreamQueued(stream))) / unsigned(sizeof(StereoFloat));
}

std::optional<double> SDLSoundDriver::getQueuedDuration() const
{
	if (muted) return {};

	// What's queued in the stream only changes when the device takes data,
	// so in steps of (typically) 10-20ms. In between the device plays
	// what it took. To get a value that changes smoothly, subtract what
	// was (in effect) played since the last pull: the time since then, but
	// not more than what was taken.
	auto frames = double(getQueued());
	if (auto pullTime = lastPullTime.load()) {
		auto played = double(Timer::getTime() - pullTime) * 1e-6 * double(frequency);
		frames -= std::min(played, double(lastPullFrames.load()));
	}
	return std::max(0.0, frames) / double(frequency);
}

void SDLSoundDriver::uploadBuffer(std::span<const StereoFloat> buffer)
{
	if (buffer.empty()) return;

	auto getFree = [&] {
		auto queued = getQueued();
		return (queued < maxQueued) ? (maxQueued - queued) : 0;
	};
	unsigned free = getFree();
	if (buffer.size() > free) {
		auto* board = reactor.getMotherBoard();
		if (board && !board->getMSXMixer().isSynchronousMode() && // when not recording
		    reactor.getGlobalSettings().getThrottleManager().isThrottled()) {
			// The emulation runs too far ahead of the sound device:
			// wait till the device has taken enough. (RealTime will
			// notice that the emulation is behind on its schedule,
			// and then it doesn't sleep.)
			do {
				Timer::sleep(5000); // 5ms
				free = getFree();
			} while (buffer.size() > free);
		} else {
			// drop excess samples
			buffer = buffer.subspan(0, free);
		}
	}
	// On failure this sound is lost, there's nothing else we can do.
	(void)SDL_PutAudioStreamData(stream, buffer.data(), narrow<int>(buffer.size_bytes()));
}

} // namespace openmsx
