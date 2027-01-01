#include <format>
#include <functional>
#include <source_location>

#include <magic_enum/magic_enum.hpp>

#include "http/json/json_command_tracker.h"
#include "http/json/json_equipment.h"
#include "http/websocket_event.h"
#include "http/websocket_equipment.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{
	namespace
	{
		nlohmann::json BuildAlertPayload(const std::string& condition, bool raised, std::int64_t ts, const std::string& detail, const nlohmann::json& params)
		{
			nlohmann::json alert_payload{
				{ "condition", condition },
				{ "state", raised ? "raised" : "cleared" },
				{ "ts", ts },
				{ "detail", detail }
			};

			// Structured values behind the detail prose (additive; absent
			// when the transition carries none) — the UI builds translated
			// alert text from condition + params (docs/i18n.md).
			if (params.is_object() && !params.empty())
			{
				alert_payload["params"] = params;
			}

			return alert_payload;
		}
	}
	// unnamed namespace

	WebSocket_Equipment::WebSocket_Equipment(Kernel::HubLocator& hub_locator) :
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_EquipmentHub(hub_locator.Find<Kernel::EquipmentHub>()),
		m_CommandTracker(hub_locator.TryFind<Kernel::CommandTracker>())
	{
		// Connect signals that broadcast messages to all connections
		if (m_DataHub)
		{
			m_ConfigChangeSlot = m_DataHub->ConfigUpdateSignal.connect(
				[this](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
				{
					// Skip all serialisation work when no client is connected.
					if (m_Connections.empty())
					{
						return;
					}

					auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::on_config_event", std::source_location::current());
					auto payload = std::make_shared<const std::string>(HTTP::WebSocket_Event(event).Payload());
					zone->Value(payload->size());
					Broadcast(payload);
				});

			m_SystemStateSlot = m_DataHub->SystemStateSignal.connect(
				[this]()
				{
					if (!m_Connections.empty())
					{
						Broadcast(SystemStatePayload());
					}
				});
		}

		if (m_EquipmentHub)
		{
			m_StatusChangeSlot = m_EquipmentHub->EquipmentStatusChangeSignal.connect(
				[this](const std::shared_ptr<Kernel::EquipmentHub_SystemEvent>& event)
				{
					// Skip all serialisation work when no client is connected.
					if (m_Connections.empty())
					{
						return;
					}

					auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::on_status_event", std::source_location::current());
					auto payload = std::make_shared<const std::string>(HTTP::WebSocket_Event(event).Payload());
					zone->Value(payload->size());
					Broadcast(payload);
				});

			// Alerting (WS3): broadcast each fault-condition transition to clients.
			m_AlertSlot = m_EquipmentHub->AlertTransitionSignal.connect(
				[this](const std::string& condition, bool raised, std::int64_t ts, const std::string& detail, const nlohmann::json& params)
				{
					BroadcastAlert(condition, raised, ts, detail, params);
				});
		}

		if (m_CommandTracker)
		{
			m_CommandFinishedSlot = m_CommandTracker->CommandFinishedSignal.connect(
				[this](const Kernel::TrackedCommand& command)
				{
					BroadcastCommandOutcome(command);
				});
		}
	}

	void WebSocket_Equipment::BroadcastCommandOutcome(const Kernel::TrackedCommand& command)
	{
		// Skip all serialisation work when no client is connected.
		if (m_Connections.empty())
		{
			return;
		}

		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::on_command_outcome", std::source_location::current());
		auto payload = std::make_shared<const std::string>(HTTP::WebSocket_Event(WebSocket_EventTypes::CommandOutcome, nlohmann::json(command)).Payload());
		zone->Value(payload->size());
		Broadcast(payload);
	}

	void WebSocket_Equipment::BroadcastAlert(const std::string& condition, bool raised, std::int64_t ts, const std::string& detail, const nlohmann::json& params)
	{
		if (m_Connections.empty())
		{
			return;
		}

		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::on_alert_event", std::source_location::current());
		const auto alert_payload = BuildAlertPayload(condition, raised, ts, detail, params);
		auto payload = std::make_shared<const std::string>(HTTP::WebSocket_Event(WebSocket_EventTypes::AlertTransition, alert_payload).Payload());
		zone->Value(payload->size());
		Broadcast(payload);
	}

	void WebSocket_Equipment::Broadcast(const std::shared_ptr<const std::string>& payload)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::Broadcast", std::source_location::current());

		m_ThreadChecker.Check();

		for (auto& [id, queue] : m_Connections)
		{
			if (queue.size() >= MAX_MESSAGE_QUEUE_SIZE)
			{
				queue.pop_front();

				if ((++m_DroppedMessageCount % DROPPED_MESSAGE_LOG_INTERVAL) == 1)
				{
					LogWarning(Channel::Web, [count = m_DroppedMessageCount]
						{
							return std::format("WebSocket_Equipment: connection queue full; dropped {} state update(s) so far", count);
						});
				}
			}

			// shared_ptr copy: a single serialised payload is shared across all queues.
			queue.push_back(payload);
			MessageQueued(id);
		}
	}

	std::shared_ptr<const std::string> WebSocket_Equipment::SystemStatePayload() const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebSocket_Equipment::SystemStatePayload", std::source_location::current());

		nlohmann::json state_payload;

		std::string state = "ready";
		if (!m_DataHub->EmulationDisabled && m_DataHub->PoolConfiguration == Kernel::PoolConfigurations::Unknown)
			state = "starting";
		if (m_DataHub->Mode() == Kernel::EquipmentMode::Service)
			state = "service_mode";
		if (m_DataHub->Mode() == Kernel::EquipmentMode::TimeOut)
			state = "timeout_mode";

		state_payload["state"] = state;
		state_payload["pool_configuration"] = std::string{ magic_enum::enum_name(m_DataHub->PoolConfiguration) };
		state_payload["equipment_mode"] = std::string{ magic_enum::enum_name(m_DataHub->Mode()) };
		JSON::AddPanelState(state_payload, *m_DataHub);

		// AlertTransition frames carry edges only. Send the alerts that are raised
		// now, so a client that connects during a fault (or reconnects after it
		// cleared) starts from the correct set.
		if (m_EquipmentHub)
		{
			nlohmann::json alerts = nlohmann::json::array();
			for (const auto& [condition, alert] : m_EquipmentHub->ActiveAlerts())
			{
				alerts.push_back(BuildAlertPayload(condition, true, alert.ts, alert.detail, alert.params));
			}
			state_payload["alerts"] = std::move(alerts);
		}

		return std::make_shared<const std::string>(WebSocket_Event(WebSocket_EventTypes::SystemStateUpdate, state_payload).Payload());
	}

	std::optional<std::string> WebSocket_Equipment::DequeueMessage(ConnectionId connId)
	{
		auto it = m_Connections.find(connId);
		if (it == m_Connections.end() || it->second.empty())
		{
			return std::nullopt;
		}

		auto msg = std::move(it->second.front());
		it->second.pop_front();
		return *msg;
	}

	WebSocket_Equipment::ConnectionId WebSocket_Equipment::OnOpen()
	{
		auto connId = m_NextConnectionId++;
		m_Connections[connId] = {};

		LogDebug(Channel::Web, std::format("WebSocket_Equipment: connection {} opened ({} total)", connId, m_Connections.size()));

		if (m_DataHub)
		{
			auto& queue = m_Connections[connId];
			if (queue.size() >= MAX_MESSAGE_QUEUE_SIZE)
			{
				queue.pop_front();
			}
			queue.push_back(SystemStatePayload());
		}

		return connId;
	}

	void WebSocket_Equipment::OnMessage(ConnectionId /*connId*/, const boost::beast::flat_buffer& /*buffer*/)
	{
		// Intentionally empty: this is a broadcast-only endpoint; inbound client
		// messages are ignored.
	}

	void WebSocket_Equipment::OnPublish(ConnectionId /*connId*/)
	{
		// Intentionally empty: publishing is signal-driven via Broadcast(), so there
		// is no per-connection publish work to perform here.
	}

	void WebSocket_Equipment::OnClose(ConnectionId connId)
	{
		m_Connections.erase(connId);
		LogDebug(Channel::Web, std::format("WebSocket_Equipment: connection {} closed ({} remaining)", connId, m_Connections.size()));
	}

	void WebSocket_Equipment::OnError(ConnectionId connId)
	{
		m_Connections.erase(connId);
		LogDebug(Channel::Web, std::format("WebSocket_Equipment: connection {} error ({} remaining)", connId, m_Connections.size()));
	}

}
// namespace AqualinkAutomate::HTTP
