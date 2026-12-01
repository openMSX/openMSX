#ifndef AY8910WRITELOGGER_HH
#define AY8910WRITELOGGER_HH

#include "AY8910.hh"
#include "Command.hh"
#include "EmuTime.hh"
#include "Observer.hh"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace openmsx {

class MSXMotherBoard;

/** Proof of concept: log all register writes of all AY8910 instances in a
  * machine, without AY8910 knowing anything about this class.
  *
  * On start() we search the sound devices that are registered in the
  * MSXMixer for AY8910 instances, and attach one observer per instance.
  * Sound devices that get added later are not (yet) picked up.
  */
class AY8910WriteLogger
{
public:
	explicit AY8910WriteLogger(MSXMotherBoard& motherBoard);

	void start();
	void stop();
	[[nodiscard]] bool isActive() const { return active; }

private:
	// One observer per AY8910 instance, so that per-chip state can be kept.
	class ChipLogger final : public Observer<AY8910, unsigned, uint8_t, EmuTime>
	{
	public:
		ChipLogger(AY8910WriteLogger& parent, AY8910& chip);
		~ChipLogger();

	private:
		// Observer<AY8910, ...>
		void update(const AY8910& chip, unsigned reg, uint8_t value,
		            EmuTime time) noexcept override;
		void subjectDeleted(const AY8910& chip) override;

	private:
		AY8910WriteLogger& parent;
		AY8910* chip; // nullptr once the chip is deleted
		const std::string name; // copy: still needed after the chip is deleted
		unsigned numWrites = 0;
	};

	void remove(const ChipLogger& logger);

private:
	MSXMotherBoard& motherBoard;

	struct Cmd final : Command {
		explicit Cmd(CommandController& commandController);
		void execute(std::span<const TclObject> tokens, TclObject& result) override;
		[[nodiscard]] std::string help(std::span<const TclObject> tokens) const override;
		void tabCompletion(std::vector<std::string>& tokens) const override;
	} command;

	std::vector<std::unique_ptr<ChipLogger>> loggers;
	bool active = false;
};

} // namespace openmsx

#endif
