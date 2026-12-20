// Based on code written by:
//   (2017) NataliaPC aka @ishwin74
//   Under GPL License

#include "TsxImage.hh"

#include "TsxParser.hh"

#include "CliComm.hh"
#include "Clock.hh"
#include "File.hh"
#include "FilePool.hh"
#include "Filename.hh"
#include "MSXException.hh"

#include "xrange.hh"

#include <algorithm>

namespace openmsx {

TsxImage::TsxImage(const Filename& filename, FilePool& filePool, CliComm& cliComm)
{
	File file(filename.getResolved());
	try {
		TsxParser parser(file.mmap<const uint8_t>());

		// Move the parsed waveform here
		output = std::move(parser.stealOutput());
		index.reserve(output.size() / INDEX_STEP + 1);
		for (auto i : xrange(output.size())) {
			if ((i % INDEX_STEP) == 0) index.push_back(totalTStates);
			totalTStates += TsxParser::segmentLength(output[i]);
		}

		// Translate the TsxReader-filetype to a CassetteImage-filetype
		if (auto type = parser.getFirstFileType()) {
			setFirstFileType([&] {
				switch (*type) {
				case TsxParser::FileType::ASCII:  return CassetteImage::FileType::ASCII;
				case TsxParser::FileType::BINARY: return CassetteImage::FileType::BINARY;
				case TsxParser::FileType::BASIC:  return CassetteImage::FileType::BASIC;
				default:                          return CassetteImage::FileType::UNKNOWN;
				}
			}(), filename);
		}

		// Print embedded messages
		for (const auto& msg : parser.getMessages()) {
			cliComm.printInfo(msg);
		}
	} catch (const std::string& msg) {
		throw MSXException(filename.getOriginal(), ": ", msg);
	}

	// Conversion successful, now calculate sha1sum
	setSha1Sum(filePool.getSha1Sum(file, filename.getResolved()));
}

int8_t TsxImage::getValueAt(uint64_t tState, Cursor& cursor) const
{
	if ((tState < cursor.start) || (cursor.blockEnd <= tState)) [[unlikely]] {
		// Not in the current block of INDEX_STEP segments (e.g. the first
		// lookup, rewind, fast forward): search the block in the index.
		if (tState >= totalTStates) return 0;
		auto it = std::ranges::upper_bound(index, tState);
		auto block = size_t(it - index.begin()) - 1;
		cursor.segment = block * INDEX_STEP;
		cursor.start = index[block];
		cursor.blockEnd = (it != index.end()) ? *it : totalTStates;
	}
	// Here 'tState' is in the current block, at or after the current
	// segment. Usually it's in the current or in the next segment.
	while (true) {
		auto segment = output[cursor.segment];
		auto len = TsxParser::segmentLength(segment);
		if (tState < cursor.start + len) {
			using enum TsxParser::Level;
			switch (TsxParser::segmentLevel(segment)) {
				case HIGH: return 127;
				case LOW:  return -127;
				default:   return 0;
			}
		}
		cursor.start += len;
		++cursor.segment;
	}
}

int16_t TsxImage::getSampleAt(EmuTime time) const
{
	Clock<TsxParser::TZX_Z80_FREQ> clk(EmuTime::zero());
	return int16_t(getValueAt(clk.getTicksTill(time), emuCursor) * 256);
}

EmuTime TsxImage::getEndTime() const
{
	Clock<TsxParser::TZX_Z80_FREQ> clk(EmuTime::zero());
	return clk + totalTStates;
}

unsigned TsxImage::getFrequency() const
{
	return TsxParser::OUTPUT_FREQUENCY;
}

void TsxImage::fillBuffer(unsigned pos, std::span<float*, 1> bufs, unsigned num) const
{
	// Audio output only: sample the waveform at OUTPUT_FREQUENCY.
	auto toTStates = [](uint64_t p) {
		return p * TsxParser::TZX_Z80_FREQ / TsxParser::OUTPUT_FREQUENCY;
	};
	if (toTStates(pos) < totalTStates) {
		for (auto i : xrange(num)) {
			bufs[0][i] = getValueAt(toTStates(uint64_t(pos) + i), audioCursor);
		}
	} else {
		bufs[0] = nullptr;
	}
}

float TsxImage::getAmplificationFactorImpl() const
{
	return 1.0f / 128;
}

} // namespace openmsx
