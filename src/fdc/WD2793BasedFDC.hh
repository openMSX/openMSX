// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef WD2793BASEDFDC_HH
#define WD2793BASEDFDC_HH

#include "DriveMultiplexer.hh"
#include "MSXFDC.hh"
#include "WD2793.hh"

#include <string>

namespace openmsx {

class WD2793BasedFDC : public MSXFDC
{
public:
	void reset(EmuTime time) override;

	template<typename Archive>
	void serialize(Archive& ar, unsigned version);

protected:
	explicit WD2793BasedFDC(DeviceConfig& config, const std::string& romId = {},
	                        bool needROM = true,
	                        DiskDrive::TrackMode mode = DiskDrive::TrackMode::NORMAL,
	                        DriveMultiplexer::Wiring wiring = {});
	~WD2793BasedFDC() override = default;

	DriveMultiplexer multiplexer;
	WD2793 controller;
};

REGISTER_BASE_NAME_HELPER(WD2793BasedFDC, "WD2793BasedFDC");

} // namespace openmsx

#endif
