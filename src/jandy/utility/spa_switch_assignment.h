#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace AqualinkAutomate::Utility
{

	// One decoded spa-side switch button assignment: "switch S, button B -> function".
	// Both indices are 1-based, as the controller presents them ("1:2  Pool Light").
	struct SpaSwitchAssignment
	{
		uint8_t switch_number{ 0 };
		uint8_t button_number{ 0 };
		std::string function;
	};

	// Parse a single spa-switch config row as shown by EITHER controller UI:
	//   * iAQ "Spa Remotes" page (IAQ_TableMessage): "1:2\tPool Light"  (tab-separated)
	//   * OneTouch "Spa Switch" menu (screen line):  "1:2   Pool Light"  (space-padded)
	// The shared "<switch>:<button><whitespace><function>" shape makes one parser serve both,
	// which is what lets the feature work for any controller (open-source generality).
	//
	// Returns the assignment on a match, or std::nullopt for any line that is not an
	// assignment row (headers, blank lines, the function-picker list, etc.).
	std::optional<SpaSwitchAssignment> ParseSpaSwitchAssignmentLine(const std::string& line);

	// The function of one Spa Link button. The panel has one list of buttons, numbered from 1.
	struct SpaLinkAssignment
	{
		uint8_t button_number{ 0 };
		std::string function;
	};

	// Parse a row of the OneTouch "Spa-Link / Button Setup" page: "5       Swim Jet". Returns
	// std::nullopt for all other text, which includes the "S:B" rows of the Spa Switch page.
	std::optional<SpaLinkAssignment> ParseSpaLinkAssignmentLine(const std::string& line);

	// The canonical set of functions a controller's spa-switch picker can assign to a button,
	// recovered from the OneTouch/iAQ config UI (docs/alwin32/spaside-remotes.md). This is the
	// authoritative "what the controller can actually do" list that bounds the web UI's function
	// chooser -- a press only ever runs a function the controller already supports. Returned in the
	// controller's own picker order (so the UI lists them as the user would see when cycling it).
	// Shared/controller-agnostic so OneTouch and iAQ surface the same set; a controller that decodes
	// its live picker may override with a more precise list. The web layer additionally unions in any
	// function already in use on the install, so a strict chooser never hides a valid assignment.
	const std::vector<std::string>& KnownSpaSwitchFunctions();

}
// namespace AqualinkAutomate::Utility
