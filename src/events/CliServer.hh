// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef CLISERVER_HH
#define CLISERVER_HH

#include "Poller.hh"
#include "Socket.hh"

#include <string>
#include <thread>

namespace openmsx {

class CommandController;
class EventDistributor;
class GlobalCliComm;

class CliServer final
{
public:
	CliServer(CommandController& commandController,
	          EventDistributor& eventDistributor,
	          GlobalCliComm& cliComm);
	~CliServer();

private:
	void mainLoop();
	[[nodiscard]] SOCKET createSocket();
	void exitAcceptLoop();

private:
	CommandController& commandController;
	EventDistributor& eventDistributor;
	GlobalCliComm& cliComm;

	std::thread thread;
	std::string socketName;
	SOCKET listenSock = OPENMSX_INVALID_SOCKET;
	Poller poller;
	[[no_unique_address]] SocketActivator socketActivator;
};

} // namespace openmsx

#endif
