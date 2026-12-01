#include "AY8910WriteLogger.hh"

#include "CommandException.hh"
#include "MSXCommandController.hh"
#include "MSXMixer.hh"
#include "MSXMotherBoard.hh"
#include "TclObject.hh"

#include "outer.hh"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <string_view>

namespace openmsx {

// class AY8910WriteLogger::ChipLogger

AY8910WriteLogger::ChipLogger::ChipLogger(AY8910WriteLogger& parent_, AY8910& chip_)
	: parent(parent_), chip(&chip_), name(chip_.getName())
{
	chip->attach(*this);
	std::fprintf(stderr, "[%s] start logging\n", name.c_str());
}

AY8910WriteLogger::ChipLogger::~ChipLogger()
{
	if (chip) chip->detach(*this);
	std::fprintf(stderr, "[%s] stop logging, saw %u register writes\n",
	             name.c_str(), numWrites);
}

void AY8910WriteLogger::ChipLogger::update(
	const AY8910& chip_, unsigned reg, uint8_t value, EmuTime time) noexcept
{
	assert(&chip_ == chip); (void)chip_;
	++numWrites;
	std::fprintf(stderr, "[%s] time=%.6f reg=%2u value=0x%02x\n",
	             name.c_str(), time.toDouble(), reg, unsigned(value));
}

void AY8910WriteLogger::ChipLogger::subjectDeleted(const AY8910& chip_)
{
	// Note: 'chip' is already (mostly) destructed at this point, the only
	// thing we can still do with it is detach.
	assert(&chip_ == chip); (void)chip_;
	chip->detach(*this);
	chip = nullptr;
	parent.remove(*this); // deletes 'this'
}


// class AY8910WriteLogger

AY8910WriteLogger::AY8910WriteLogger(MSXMotherBoard& motherBoard_)
	: motherBoard(motherBoard_)
	, command(motherBoard.getMSXCommandController())
{
}

void AY8910WriteLogger::start()
{
	if (active) return;
	active = true;
	for (const auto& info : motherBoard.getMSXMixer().getDeviceInfos()) {
		if (auto* chip = dynamic_cast<AY8910*>(info.device)) {
			loggers.push_back(std::make_unique<ChipLogger>(*this, *chip));
		}
	}
}

void AY8910WriteLogger::stop()
{
	active = false;
	loggers.clear();
}

void AY8910WriteLogger::remove(const ChipLogger& logger)
{
	auto it = std::ranges::find(loggers, &logger, &std::unique_ptr<ChipLogger>::get);
	assert(it != loggers.end());
	loggers.erase(it);
}


// class AY8910WriteLogger::Cmd

AY8910WriteLogger::Cmd::Cmd(CommandController& commandController_)
	: Command(commandController_, "ay8910_log")
{
}

void AY8910WriteLogger::Cmd::execute(std::span<const TclObject> tokens, TclObject& result)
{
	checkNumArgs(tokens, 2, "start|stop|status");
	auto& logger = OUTER(AY8910WriteLogger, command);
	executeSubCommand(tokens[1].getString(),
		"start",  [&]{ logger.start(); },
		"stop",   [&]{ logger.stop(); },
		"status", [&]{ result = logger.isActive(); });
}

std::string AY8910WriteLogger::Cmd::help(std::span<const TclObject> /*tokens*/) const
{
	return "Proof of concept: log the AY8910 (PSG) register writes to stderr.\n"
	       "ay8910_log start    Start logging all AY8910 chips in this machine\n"
	       "ay8910_log stop     Stop logging\n"
	       "ay8910_log status   Query logging state\n";
}

void AY8910WriteLogger::Cmd::tabCompletion(std::vector<std::string>& tokens) const
{
	using namespace std::literals;
	if (tokens.size() == 2) {
		static constexpr std::array cmds = {"start"sv, "stop"sv, "status"sv};
		completeString(tokens, cmds);
	}
}

} // namespace openmsx
