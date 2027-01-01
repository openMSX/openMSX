// SPDX-License-Identifier: GPL-2.0-or-later
#include "MidiOutSynth.hh"

#include "DeviceConfig.hh"
#include "File.hh"
#include "FileOperations.hh"
#include "HardwareConfig.hh"
#include "MSXMotherBoard.hh"
#include "PlugException.hh"
#include "SoundDevice.hh"
#include "XMLElement.hh"
#include "foreach_file.hh"
#include "serialize.hh"

#include "StringOp.hh"
#include "narrow.hh"

// TinySoundFont (MIT license), see src/3rdparty/TinySoundFont/tsf.h
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wundef"
#pragma clang diagnostic ignored "-Wdouble-promotion"
#pragma clang diagnostic ignored "-Wfloat-conversion"
#pragma clang diagnostic ignored "-Wimplicit-int-float-conversion"
#pragma clang diagnostic ignored "-Wnull-pointer-subtraction"
#pragma clang diagnostic ignored "-Wold-style-cast"
#pragma clang diagnostic ignored "-Wcast-qual"
#pragma clang diagnostic ignored "-Wconversion"
#pragma clang diagnostic ignored "-Wsign-conversion"
#pragma clang diagnostic ignored "-Wshadow"
#pragma clang diagnostic ignored "-Wunused-parameter"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wold-style-cast"
#pragma GCC diagnostic ignored "-Wuseless-cast"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wcast-align"
#pragma GCC diagnostic ignored "-Wfloat-equal"
#pragma GCC diagnostic ignored "-Wundef"
#endif
#define TSF_IMPLEMENTATION
#include "tsf.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <array>
#include <cassert>
#include <span>
#include <string>
#include <vector>

namespace openmsx {

static constexpr unsigned MAX_VOICES = 128;
// TinySoundFont renders at full scale, which would clip with many notes.
static constexpr float GAIN_DB = -12.0f;
static constexpr int DRUM_CHANNEL = 9; // MIDI channel 10

// The SoundFonts that are in use. Reading one is slow (all its samples are
// converted) and after a loadstate or a reverse the synthesizer of the new
// machine starts before the one of the old machine is deleted: it shares the
// samples that are in memory already instead of reading the file again.
namespace {
struct SharedFont {
	std::string filename;
	tsf* master; // never plays: the synthesizers use copies of it
	unsigned users;
};
std::vector<SharedFont> sharedFonts;

// A copy of a shared SoundFont, to play with.
class FontHandle
{
public:
	/** Throws PlugException. */
	explicit FontHandle(const std::string& filename);
	~FontHandle();
	FontHandle(const FontHandle&) = delete;
	FontHandle& operator=(const FontHandle&) = delete;

	[[nodiscard]] tsf* get() const { return font; }

private:
	tsf* font;   // the copy to play with
	tsf* master; // identifies the SharedFont
};

FontHandle::FontHandle(const std::string& filename)
{
	try {
		auto it = std::ranges::find(sharedFonts, filename, &SharedFont::filename);
		if (it == sharedFonts.end()) {
			File file(filename);
			auto mapped = file.mmap<const uint8_t>();
			tsf* m = tsf_load_memory(mapped.data(), narrow<int>(mapped.size()));
			if (!m) {
				throw PlugException("'", filename, "' is not a valid SoundFont (.sf2) file");
			}
			it = sharedFonts.insert(sharedFonts.end(), SharedFont{filename, m, 0});
		}
		font = tsf_copy(it->master);
		if (!font) {
			if (it->users == 0) {
				tsf_close(it->master);
				sharedFonts.erase(it);
			}
			throw PlugException("Out of memory for the SoundFont '", filename, "'");
		}
		master = it->master;
		++it->users;
	} catch (PlugException&) {
		throw;
	} catch (MSXException& e) {
		throw PlugException("Cannot read the SoundFont '", filename, "': ", e.getMessage());
	}
}

FontHandle::~FontHandle()
{
	tsf_close(font);
	auto it = std::ranges::find(sharedFonts, master, &SharedFont::master);
	assert(it != sharedFonts.end());
	if (--it->users == 0) {
		tsf_close(it->master);
		sharedFonts.erase(it);
	}
}
} // namespace

// The sound device in the mixer of the machine: it renders the SoundFont.
class MidiSynthSound final : public SoundDevice
{
public:
	/** Throws PlugException. */
	MidiSynthSound(MSXMotherBoard& motherBoard, const std::string& filename);
	~MidiSynthSound();

	/** Play a complete MIDI message. */
	void message(std::span<const uint8_t> msg, EmuTime time);

	// SoundDevice
	[[nodiscard]] std::string getChannelDisplayName(unsigned channel) const override;
	void setOutputRate(unsigned hostSampleRate, double speed) override;
	bool updateBuffer(size_t length, float* buffer, EmuTime time) override;

protected:
	[[nodiscard]] float getAmplificationFactorImpl() const override {
		return 1.0f; // already in [-1, 1]
	}
	void generateChannels(std::span<float*> buffers, unsigned num) override;

private:
	void reset();

private:
	FontHandle font;
	std::vector<float> rendered; // left, then right output of TinySoundFont
};

static DeviceConfig makeConfig(MSXMotherBoard& motherBoard)
{
	static XMLElement* xml = [] {
		auto& doc = XMLDocument::getStaticDocument();
		XMLElement* result = doc.allocateElement("midisynth");
		// 32767: no extra scaling (the volume setting of the device does that)
		result->setFirstChild(doc.allocateElement("sound"))
		      ->setFirstChild(doc.allocateElement("volume", "32767"));
		return result;
	}();
	assert(motherBoard.getMachineConfig());
	return DeviceConfig(*motherBoard.getMachineConfig(), *xml);
}

MidiSynthSound::MidiSynthSound(MSXMotherBoard& motherBoard, const std::string& filename)
	: SoundDevice(motherBoard.getMSXMixer(), "MIDI-synth",
	              "General MIDI synthesizer (SoundFont)",
	              2, 44100 /*dummy, see setOutputRate()*/, SoundDevice::Output::STEREO) // channel 0: left, 1: right
	, font(filename)
{
	tsf_set_max_voices(font.get(), MAX_VOICES);
	reset();
	registerSound(makeConfig(motherBoard));
	// The channels of a sound device are mono: one for each side.
	auto time = motherBoard.getCurrentTime();
	setChannelOutputs(0, true, false, time);
	setChannelOutputs(1, false, true, time);
}

MidiSynthSound::~MidiSynthSound()
{
	unregisterSound();
}

void MidiSynthSound::reset()
{
	tsf_reset(font.get());
	// channel 10 plays the drum kits
	tsf_channel_set_bank_preset(font.get(), DRUM_CHANNEL, 128, 0);
}

std::string MidiSynthSound::getChannelDisplayName(unsigned channel) const
{
	assert(channel < 2);
	return (channel == 0) ? "L" : "R";
}

void MidiSynthSound::setOutputRate(unsigned hostSampleRate, double /*speed*/)
{
	setInputRate(hostSampleRate);
	tsf_set_output(font.get(), TSF_STEREO_UNWEAVED, narrow<int>(hostSampleRate), GAIN_DB);
}

void MidiSynthSound::message(std::span<const uint8_t> msg, EmuTime time)
{
	// MidiOutDevice::recvByte() rebuilds the messages from the byte stream:
	// we only get complete messages, with the status byte also for running
	// status. Incomplete messages are dropped.
	assert(!msg.empty());
	uint8_t status = msg[0];
	if (status < 0x80) {
		return; // the next part of a long SysEx message
	}
	if (status >= 0xF0) {
		// System messages. Only 'General MIDI System On' is handled.
		static constexpr std::array<uint8_t, 6> gmOn = {0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7};
		if ((msg.size() >= gmOn.size()) &&
		    std::ranges::equal(msg.first(gmOn.size()), gmOn)) {
			updateStream(time);
			reset();
		}
		return;
	}
	// program change and channel pressure have 1 data byte, the others 2
	assert(msg.size() == (((status & 0xE0) == 0xC0) ? 2 : 3));
	// Produce the sound until now, so the message acts at the right moment.
	updateStream(time);

	int channel = status & 0x0F;
	switch (status & 0xF0) {
	case 0x80:
		tsf_channel_note_off(font.get(), channel, msg[1]);
		break;
	case 0x90:
		if (msg[2] == 0) {
			tsf_channel_note_off(font.get(), channel, msg[1]);
		} else {
			tsf_channel_note_on(font.get(), channel, msg[1], narrow<float>(msg[2]) * (1.0f / 127.0f));
		}
		break;
	case 0xB0:
		// bank select, volume, pan, expression, sustain, RPN/data entry,
		// all sound off, all notes off, reset all controllers
		tsf_channel_midi_control(font.get(), channel, msg[1], msg[2]);
		break;
	case 0xC0:
		tsf_channel_set_presetnumber(font.get(), channel, msg[1], channel == DRUM_CHANNEL);
		break;
	case 0xE0:
		tsf_channel_set_pitchwheel(font.get(), channel, msg[1] | (msg[2] << 7));
		break;
	default:
		// polyphonic and channel aftertouch: not supported by the synth
		break;
	}
}

void MidiSynthSound::generateChannels(std::span<float*> buffers, unsigned num)
{
	assert(buffers.size() == 2);
	if (tsf_active_voice_count(font.get()) == 0) {
		buffers[0] = buffers[1] = nullptr; // silence
		return;
	}
	// Overwrite instead of add: the two channels never share a buffer. They
	// are in different groups (see updateChannelGroups()) because their
	// left/right factors are fixed in the constructor, and the balance
	// setting of the device does not change these (it is applied later, by
	// MSXMixer).
	assert(buffers[0] != buffers[1]);
	// TinySoundFont renders all left samples, then all right samples. The
	// buffers of the two channels are never adjacent (see mixChannels()),
	// so render into 'rendered' and copy.
	rendered.resize(2 * size_t(num));
	tsf_render_float(font.get(), rendered.data(), narrow<int>(num), 0);
	std::span all{rendered};
	std::ranges::copy(all.first(num), buffers[0]);
	std::ranges::copy(all.subspan(num), buffers[1]);
}

bool MidiSynthSound::updateBuffer(size_t length, float* buffer, EmuTime /*time*/)
{
	return mixChannels(buffer, length);
}


// MidiOutSynth ==============================================================

// The default value of the setting: the SoundFont that openMSX finds itself,
// or an empty string.
static std::string findSoundFont()
{
	// 1) the first .sf2 file in a 'soundfonts' folder of openMSX (user, then system)
	for (const auto& dataDir : {FileOperations::getUserDataDir(),
	                            FileOperations::getSystemDataDir()}) {
		std::vector<std::string> found;
		foreach_file(FileOperations::join(dataDir, "soundfonts"),
		             [&](const std::string& fullName, std::string_view name) {
			if (StringOp::casecmp()(FileOperations::getExtension(name), ".sf2")) {
				found.push_back(fullName);
			}
		});
		if (!found.empty()) {
			return std::ranges::min(found);
		}
	}
	// 2) the default SoundFont of the system
	static constexpr std::array<zstring_view, 5> systemFonts = {
		"/usr/share/sounds/sf2/default-GM.sf2",       // Debian, Ubuntu
		"/usr/share/soundfonts/default.sf2",          // Fedora
		"/usr/share/soundfonts/FluidR3_GM.sf2",       // Arch Linux
		"/usr/share/sounds/sf2/FluidR3_GM.sf2",       // Debian, Ubuntu
		"/usr/local/share/sounds/sf2/FluidR3_GM.sf2", // FreeBSD
	};
	for (auto f : systemFonts) {
		if (FileOperations::isRegularFile(f)) return std::string(f);
	}
	return {};
}

MidiOutSynth::MidiOutSynth(MSXMotherBoard& motherBoard_)
	: motherBoard(motherBoard_)
	, soundFontSetting(
		motherBoard_.getCommandController(), "midi-out-synth-soundfont",
		"SoundFont (.sf2) file played by the 'midi-out-synth' pluggable. "
		"The default is the SoundFont that openMSX found itself.", findSoundFont())
{
}

MidiOutSynth::~MidiOutSynth() = default;

void MidiOutSynth::start()
{
	auto value = soundFontSetting.getString();
	if (value.empty()) {
		throw PlugException(
			"No SoundFont found: put a .sf2 file in ",
			FileOperations::join(FileOperations::getUserDataDir(), "soundfonts"),
			" and restart openMSX, or set 'midi-out-synth-soundfont' to a .sf2 file");
	}
	sound = std::make_unique<MidiSynthSound>(
		motherBoard, FileOperations::expandTilde(std::string(value)));
}

void MidiOutSynth::stop()
{
	sound.reset();
}

void MidiOutSynth::plugHelper(Connector& /*connector*/, EmuTime /*time*/)
{
	start();
}

void MidiOutSynth::unplugHelper(EmuTime /*time*/)
{
	clearBuffer();
	stop();
}

zstring_view MidiOutSynth::getName() const
{
	return "midi-out-synth";
}

zstring_view MidiOutSynth::getDescription() const
{
	return "General MIDI synthesizer that plays a SoundFont. Plug it into a "
	       "MIDI out connector to hear the MIDI inside openMSX. The SoundFont "
	       "(.sf2 file) is the one of the 'midi-out-synth-soundfont' setting; by "
	       "default the one that openMSX found itself.";
}

void MidiOutSynth::recvMessage(const std::vector<uint8_t>& message, EmuTime time)
{
	if (sound) sound->message(message, time);
}

template<typename Archive>
void MidiOutSynth::serialize(Archive& /*ar*/, unsigned /*version*/)
{
	// The notes that sound are not saved. After a loadstate or a reverse the
	// connector is plugged again without plugHelper(): load the SoundFont
	// again (the synthesizer starts silent).
	if constexpr (Archive::IS_LOADER) {
		start();
	}
}
INSTANTIATE_SERIALIZE_METHODS(MidiOutSynth);
REGISTER_POLYMORPHIC_INITIALIZER(Pluggable, MidiOutSynth, "MidiOutSynth");

} // namespace openmsx
