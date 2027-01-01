// SPDX-License-Identifier: GPL-2.0-or-later
#include "WD2793BasedFDC.hh"

#include "MSXException.hh"
#include "XMLElement.hh"
#include "serialize.hh"

namespace openmsx {

// The optional <ready> element in the config overrides where the READY input
// of the FDC is connected to, for boards that differ from the usual wiring of
// their connection style.
[[nodiscard]] static DriveMultiplexer::Wiring applyReadyConfig(
	const DeviceConfig& config, DriveMultiplexer::Wiring wiring)
{
	const auto* readyEl = config.findChild("ready");
	if (!readyEl) return wiring;

	using enum DriveMultiplexer::Wiring::Ready;
	auto value = readyEl->getData();
	if (value == "drive") {
		wiring.ready = DRIVE;
	} else if (value == "motor") {
		wiring.ready = MOTOR;
	} else if (value == "always") {
		wiring.ready = ALWAYS;
	} else {
		throw MSXException("Invalid value for <ready>: \"", value,
		                   "\", expected \"drive\", \"motor\" or \"always\".");
	}
	return wiring;
}

WD2793BasedFDC::WD2793BasedFDC(DeviceConfig& config, const std::string& romId,
                               bool needROM, DiskDrive::TrackMode trackMode,
                               DriveMultiplexer::Wiring wiring)
	: MSXFDC(config, romId, needROM, trackMode, wiring.missingDriveWriteProtected,
	         [this](EmuTime time) { controller.indexChanged(time); })
	, multiplexer(drives, applyReadyConfig(config, wiring))
	, controller(getScheduler(), multiplexer, getCliComm(), getCurrentTime(),
	             config.getXML()->getName() == "WD1770")
{
}

void WD2793BasedFDC::reset(EmuTime time)
{
	controller.reset(time);
}

template<typename Archive>
void WD2793BasedFDC::serialize(Archive& ar, unsigned /*version*/)
{
	ar.template serializeBase<MSXFDC>(*this);
	ar.serialize("multiplexer", multiplexer,
	             "wd2793",      controller);
}
INSTANTIATE_SERIALIZE_METHODS(WD2793BasedFDC);

} // namespace openmsx
