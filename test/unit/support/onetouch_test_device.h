#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include "jandy/devices/onetouch_device.h"

namespace AqualinkAutomate::Test
{

	// Test-only subclass that exposes the drivers the OneTouch unit tests need: forcing the fault
	// operating states, reading whether the device recovered to NormalOperation, presenting a screen
	// line / cursor as an incoming frame would, and running one real controller update. These used
	// to be protected "*ForTest" seams ON OneTouchDevice; moving them onto this subclass keeps the
	// production class free of test-only methods (it just makes the members they touch protected).
	//
	// The tests derive their own device types from this, so their existing `device.X()` call sites
	// are unchanged.
	struct SeamedOneTouchDevice : public Devices::OneTouchDevice
	{
		using Devices::OneTouchDevice::OneTouchDevice;   // inherit constructors

		// Force the dead-end fault states so a test can verify actuation is refused and that the
		// device subsequently recovers when comms resume.
		void ForceScrapingFaultedForTest() { m_OpState = OperatingStates::ScrapingFaulted; }
		void ForceFaultHasOccurredForTest() { m_OpState = OperatingStates::FaultHasOccurred; }

		// True once the device has recovered to NormalOperation (the OperatingStates enum is not
		// public, so a test cannot read m_OpState directly).
		bool IsInNormalOperationForTest() const { return m_OpState == OperatingStates::NormalOperation; }

		// Render text onto a screen line exactly as an incoming MessageLong would, so a test can
		// present a recognised page before driving a Status frame.
		void RenderScreenLineForTest(uint8_t line_number, const std::string& text)
		{
			ScreenMode(Devices::Capabilities::ScreenModes::Updating);
			ProcessScreenEvent(Utility::ScreenDataPageUpdaterImpl::evUpdate(line_number, text));
			ProcessScreenUpdates();
		}

		// Drive one Status-message controller update as if a Status frame arrived for our device id.
		void DeliverStatusFrameForTest() { ProcessControllerUpdates(true); }

		// Set the cursor line exactly as an incoming PDAMessage_Highlight would (0xFF = clear-all).
		void SetHighlightedLineForTest(uint8_t line_number) { m_HighlightedLine = line_number; }

		// Read back the tracked cursor line, so a test can assert what the message router made of
		// an incoming PDAMessage_Highlight (a real line id, the 0xFF clear-all sentinel, or an
		// out-of-range line id that must be rejected).
		uint8_t HighlightedLineForTest() const { return m_HighlightedLine; }

		// Fire the watchdog exactly as Restartable::PollAll() would once the timeout has elapsed
		// with no bus activity (CheckWatchdog / Now / GetTimeout are the protected Restartable
		// seams), so a test can drive the WatchdogTimeoutOccurred() op-state transitions.
		void FireWatchdogTimeoutForTest() { CheckWatchdog(Now() + GetTimeout() + std::chrono::seconds(1)); }

		using Devices::OneTouchDevice::StartClockGoal;

		// Hold a key as a crawl step does between two Status frames, and ask if it may still be sent.
		void QueueKeyForTest(Navigation::NavKeyCommand key) { QueueKey(key); }
		bool QueuedKeyStillValidForTest() const { return IsQueuedKeyStillValid(); }

		// Is a keypad goal in flight?
		bool KeypadBusyForTest() const { return GoalInProgress(); }

		// Ask for the read of the controller programs, as the end of the start-up scrape does.
		void RequestStartupProgramReadForTest() { m_StartupProgramReadPending = true; }

		// Record bus activity exactly as the message router does for every frame addressed to us.
		void ResumePollingForTest() { Kick(); }
	};

}
// namespace AqualinkAutomate::Test
