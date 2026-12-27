#pragma once

namespace AqualinkAutomate::Serial::RFC2217
{

	enum class State
	{
		DATA,
		IAC,
		COMMAND,
		SUBNEG,
		SUBNEG_IAC
	};

	// One direction of a Telnet option. We reply only when the state changes, so that two
	// peers cannot answer each other for ever (RFC 854, RFC 1143).
	enum class OptionState
	{
		No,
		Requested,
		Yes
	};

}
// namespace AqualinkAutomate::Serial::RFC2217
