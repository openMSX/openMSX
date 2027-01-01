// SPDX-License-Identifier: GPL-2.0-or-later
#include "RealTime.hh"

#include "BooleanSetting.hh"
#include "Event.hh"
#include "EventDelay.hh"
#include "EventDistributor.hh"
#include "GlobalSettings.hh"
#include "MSXMixer.hh"
#include "MSXMotherBoard.hh"
#include "Mixer.hh"
#include "Reactor.hh"
#include "ThrottleManager.hh"
#include "Timer.hh"

#include "narrow.hh"
#include "unreachable.hh"

#include <algorithm>

namespace openmsx {

const double   SYNC_INTERVAL = 0.08;  // s
const int64_t  MAX_LAG       = 200000; // us
const uint64_t ALLOWED_LAG   =  20000; // us

// See RealTime::calcSoundCorrection()
const double   SOUND_MARGIN         = 10000.0; // us
const double   SOUND_GAIN           = 0.2;
const double   MAX_SOUND_CORRECTION = 2000.0;  // us

RealTime::RealTime(
		MSXMotherBoard& motherBoard_, GlobalSettings& globalSettings,
		EventDelay& eventDelay_)
	: Schedulable(motherBoard_.getScheduler())
	, motherBoard(motherBoard_)
	, eventDistributor(motherBoard.getReactor().getEventDistributor())
	, eventDelay(eventDelay_)
	, speedManager   (globalSettings.getSpeedManager())
	, throttleManager(globalSettings.getThrottleManager())
	, pauseSetting   (globalSettings.getPauseSetting())
	, powerSetting   (globalSettings.getPowerSetting())
{
	speedManager.attach(*this);
	throttleManager.attach(*this);
	pauseSetting.attach(*this);
	powerSetting.attach(*this);

	resync();

	for (auto type : {EventType::FINISH_FRAME, EventType::FRAME_DRAWN}) {
		eventDistributor.registerEventListener(type, *this);
	}
}

RealTime::~RealTime()
{
	for (auto type : {EventType::FRAME_DRAWN, EventType::FINISH_FRAME}) {
		eventDistributor.unregisterEventListener(type, *this);
	}
	powerSetting.detach(*this);
	pauseSetting.detach(*this);
	throttleManager.detach(*this);
	speedManager.detach(*this);
}

double RealTime::getRealDuration(EmuTime time1, EmuTime time2) const
{
	return (time2 - time1).toDouble() / speedManager.getSpeed();
}

EmuDuration RealTime::getEmuDuration(double realDur) const
{
	return EmuDuration::sec(realDur * speedManager.getSpeed());
}

bool RealTime::timeLeft(uint64_t us, EmuTime time) const
{
	auto realDuration = static_cast<uint64_t>(
		getRealDuration(emuTime, time) * 1000000ULL);
	auto currentRealTime = Timer::getTime();
	return (currentRealTime + us) <
	           (idealRealTime + realDuration + ALLOWED_LAG);
}

void RealTime::sync(EmuTime time, bool allowSleep)
{
	if (allowSleep) {
		removeSyncPoint();
	}
	internalSync(time, allowSleep);
	if (allowSleep) {
		setSyncPoint(time + getEmuDuration(SYNC_INTERVAL));
	}
}

int64_t RealTime::calcSoundCorrection(EmuTime time) const
{
	// The emulation is synchronized with the system clock, but the sound
	// is played at the speed of the clock of the sound device. These two
	// are never exactly the same. So the amount of sound that's queued for
	// the sound device (generated, but not yet played) slowly grows or
	// shrinks: till the queue is full and SoundDriver has to wait (the
	// maximum delay in the sound), or till it's empty (gaps in the sound).
	//
	// To avoid both we shift our schedule a little: later when there's
	// more sound queued than we want, earlier when there's less. So in the
	// long run the emulation follows the clock of the sound device.
	//
	// How much do we want? Between two sleeps we emulate (and generate
	// sound) as fast as possible, during the sleep the sound device plays
	// that. So right before the sleep, which is now, there must be enough
	// for the whole interval till the next sleep, plus a margin.
	if (!motherBoard.isActive()) return 0;
	if (motherBoard.getMSXMixer().isSynchronousMode()) return 0; // recording
	auto queued = motherBoard.getReactor().getMixer().getQueuedDuration(); // in seconds
	if (!queued) return 0;

	auto interval = std::min(getRealDuration(lastSleepTime, time), SYNC_INTERVAL); // in seconds
	auto target = interval * 1e6 + SOUND_MARGIN; // us
	auto error = *queued * 1e6 - target; // us, positive: too much is queued
	// Only correct a part of the error per sync: the queued amount is an
	// estimate with some noise, and the frames should stay evenly spaced.
	return int64_t(std::clamp(SOUND_GAIN * error, -MAX_SOUND_CORRECTION, MAX_SOUND_CORRECTION));
}

void RealTime::internalSync(EmuTime time, bool allowSleep)
{
	if (throttleManager.isThrottled()) {
		if (allowSleep) {
			// Generate the sound up to this moment and pass it to the
			// sound driver, so that it can be played while we sleep.
			// (Otherwise the last part, up to one fragment, would
			// only be generated after the sleep.)
			motherBoard.getMSXMixer().updateStream(time);
		}
		auto realDuration = static_cast<uint64_t>(
		        getRealDuration(emuTime, time) * 1000000ULL);
		idealRealTime += realDuration;
		if (allowSleep) {
			idealRealTime += calcSoundCorrection(time);
			lastSleepTime = time;
		}
		auto currentRealTime = Timer::getTime();
		auto sleep = narrow_cast<int64_t>(idealRealTime - currentRealTime);
		if (allowSleep) {
			// want to sleep for 'sleep' us
			sleep += narrow_cast<int64_t>(sleepAdjust);
			int64_t delta = 0;
			if (sleep > 0) {
				Timer::sleep(sleep); // request to sleep for 'sleep+sleepAdjust'
				auto slept = narrow<int64_t>(Timer::getTime() - currentRealTime);
				delta = sleep - slept; // actually slept for 'slept' us
			}
			const double ALPHA = 0.2;
			sleepAdjust = sleepAdjust * (1 - ALPHA) + narrow_cast<double>(delta) * ALPHA;
		}
		if (-sleep > MAX_LAG) {
			idealRealTime = currentRealTime - MAX_LAG / 2;
		}
	}
	if (allowSleep) {
		eventDelay.sync(time);
	}

	emuTime = time;
}

void RealTime::executeUntil(EmuTime time)
{
	internalSync(time, true);
	setSyncPoint(time + getEmuDuration(SYNC_INTERVAL));
}

bool RealTime::signalEvent(const Event& event)
{
	if (!motherBoard.isActive() || !enabled) {
		// these are global events, only the active machine should
		// synchronize with real time
		return false;
	}
	visit(overloaded{
		[&](const FinishFrameEvent& ffe) {
			if (!ffe.needRender()) {
				// sync but don't sleep
				sync(getCurrentTime(), false);
			}
		},
		[&](const FrameDrawnEvent&) {
			// sync and possibly sleep
			sync(getCurrentTime(), true);
		},
		[&](const EventBase /*e*/) {
			// correct but causes excessive clang compile-time
			// UNREACHABLE;
		}
	}, event);
	return false;
}

void RealTime::update(const Setting& /*setting*/) noexcept
{
	resync();
}

void RealTime::update(const SpeedManager& /*speedManager*/) noexcept
{
	resync();
}

void RealTime::update(const ThrottleManager& /*throttleManager*/) noexcept
{
	resync();
}

void RealTime::resync()
{
	if (!enabled) return;

	idealRealTime = Timer::getTime();
	sleepAdjust = 0.0;
	removeSyncPoint();
	emuTime = getCurrentTime();
	lastSleepTime = emuTime;
	setSyncPoint(emuTime + getEmuDuration(SYNC_INTERVAL));
}

void RealTime::enable()
{
	enabled = true;
	resync();
}

void RealTime::disable()
{
	enabled = false;
	removeSyncPoint();
}

} // namespace openmsx
