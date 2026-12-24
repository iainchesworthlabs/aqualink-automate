#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "scheduling/controller_schedule.h"

namespace AqualinkAutomate::Scheduling
{
	class SchedulerService;

	//=========================================================================
	// ScheduleHandover -- finishes the app -> controller "promote" move.
	//
	// A controller write is asynchronous: accepting it does not mean the panel applied it. So
	// the app schedules that make up the promoted span stay active until the controller's own
	// program list shows the new program, and only then are removed. If the program never shows
	// up the app schedules stay as they were.
	//
	// Lives on the single cooperative poll() thread -- unsynchronised by design.
	//=========================================================================
	class ScheduleHandover
	{
	public:
		using ClockFn = std::function<std::chrono::steady_clock::time_point()>;

		// How long to wait for the program to appear. A later match is taken as a program somebody
		// else created, not as the result of this promotion.
		static constexpr std::chrono::minutes CONFIRM_TIMEOUT{ 10 };

		ScheduleHandover(std::shared_ptr<ControllerScheduleStore> store, std::shared_ptr<SchedulerService> service);

		// Remove the two app schedules once the store lists `program`.
		void Await(std::string on_uuid, std::string off_uuid, ControllerSchedule program);

		// Is this app schedule already part of a promotion that has not been confirmed yet?
		bool IsAwaiting(const std::string& uuid);

		// Compare the pending promotions with the store. Called whenever the store changes.
		void Settle();

		void SetClock(ClockFn clock) { m_Clock = std::move(clock); }

	private:
		struct Pending
		{
			std::string on_uuid;
			std::string off_uuid;
			ControllerSchedule program;
			std::chrono::steady_clock::time_point deadline;
		};

		void DropExpired();

		// The user can edit the app schedules while the write is in progress. Only remove them if
		// they still describe the program that was written.
		bool StillDescribes(const Pending& pending) const;

	private:
		std::shared_ptr<ControllerScheduleStore> m_Store;
		std::shared_ptr<SchedulerService> m_Service;
		std::vector<Pending> m_Pending;
		ClockFn m_Clock;
	};

}
// namespace AqualinkAutomate::Scheduling
