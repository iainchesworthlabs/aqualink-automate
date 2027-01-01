#include "startup/jandy_startup_service.h"

#include <format>
#include <source_location>
#include <utility>

#include "kernel/hub_locator.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "startup/jandy_startup_coordinator.h"
#include "startup/jandy_startup_environment.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Jandy::Startup
{

	JandyStartupService::JandyStartupService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, std::chrono::seconds chlorinator_setpoint_refresh_interval, std::function<bool()> is_connected)
		: m_Timer(io_context)
		, m_Environment(std::make_unique<JandyStartupEnvironment>(hub_locator, chlorinator_setpoint_refresh_interval))
		, m_Coordinator(std::make_unique<StartupCoordinator>(*m_Environment))
		, m_IsConnected(std::move(is_connected))
		, m_StatisticsHub(hub_locator.Find<Kernel::StatisticsHub>())
	{
	}

	JandyStartupService::~JandyStartupService() = default;

	void JandyStartupService::Start()
	{
		Tick();
	}

	void JandyStartupService::Stop()
	{
		m_Stopped = true;
		m_Timer.cancel();
	}

	void JandyStartupService::Tick()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("JandyStartupService::Tick", std::source_location::current());

		if (m_Stopped)
		{
			return;
		}

		if (!m_Began)
		{
			if (m_IsConnected && !m_IsConnected())
			{
				ScheduleTick();
				return;
			}

			LogInfo(Channel::Main, "Jandy auto-startup: standing up a SerialAdapter and classifying the controller from the bus");
			m_Began = true;
			m_Coordinator->Begin();
		}

		// The window starts with the first data. On a silent link there is nothing to classify, and
		// giving up here would leave the application without a controller until it is restarted.
		if (m_StatisticsHub->Serial.LastReceived.has_value())
		{
			++m_TicksElapsed;
		}

		if (const bool window_elapsed = (m_TicksElapsed >= DETECTION_WINDOW_TICKS); m_Coordinator->Advance(window_elapsed) == StartupCoordinator::Phase::Running)
		{
			LogInfo(Channel::Main, std::format("Jandy auto-startup complete: {}", m_Coordinator->Plan().rationale));
			return;  // reached steady state -- stop ticking
		}

		ScheduleTick();
	}

	void JandyStartupService::ScheduleTick()
	{
		m_Timer.expires_after(TICK_INTERVAL);
		m_Timer.async_wait([this](const boost::system::error_code& ec)
		{
			if (!ec)
			{
				Tick();
			}
		});
	}

}
// namespace AqualinkAutomate::Jandy::Startup
