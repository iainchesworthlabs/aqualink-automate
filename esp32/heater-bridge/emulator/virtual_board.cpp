#include "virtual_board.h"

#include <cstdio>
#include <utility>

namespace HeaterBridge
{

	namespace
	{
		constexpr uint64_t POLL_INTERVAL_MS{ 250 };
		constexpr uint64_t RULES_INTERVAL_MS{ 100 };
	}

	VirtualBoard::VirtualBoard(PanelSource source, std::string mode, std::string address) :
		m_Mode(std::move(mode)),
		m_Address(std::move(address)),
		m_App({}, source),
		m_Source(source)
	{
	}

	void VirtualBoard::OnPanelByte(uint8_t byte, uint64_t now_ms, const Send& send)
	{
		if (PanelSource::BenchPanel == m_Source)
		{
			return;
		}

		const auto reply = m_Listener.OnByte(byte, m_App.Outputs().report, m_App.MayAnswer(), now_ms);
		if (!reply)
		{
			return;
		}

		if (send(reply->View()))
		{
			++m_Link.replies_sent;
			m_Link.has_answered = true;
			m_Link.last_answer_ms = now_ms;
			m_Listener.NoteSent(*reply, now_ms);
		}
		else
		{
			++m_Link.replies_dropped;
		}
	}

	void VirtualBoard::AskAsBenchPanel(uint64_t now_ms)
	{
		m_LastPollMs = now_ms;
		const auto request = EncodeFrame(JxiDevice::ADDRESS, m_App.Bench().Request());
		for (const auto byte : request.View())
		{
			const auto reply = m_Listener.OnByte(byte, m_App.Outputs().report, m_App.MayAnswer(), now_ms);
			if (!reply)
			{
				continue;
			}

			++m_Link.replies_sent;
			m_Link.has_answered = true;
			m_Link.last_answer_ms = now_ms;
			m_Listener.NoteSent(*reply, now_ms);

			JandyFrameDecoder decoder;
			for (const auto reply_byte : reply->View())
			{
				if (decoder.Push(reply_byte))
				{
					m_App.Bench().OnReply(decoder.Frame(), m_App.AppMs());
				}
			}
		}
	}

	void VirtualBoard::Update(uint64_t now_ms)
	{
		if (m_App.TakeLinkReset() || (m_Source != m_App.Source()))
		{
			m_Source = m_App.Source();
			m_Listener = BusListener(&m_Log);
			m_Link = {};
		}
		if (m_App.TakeSafetyReset())
		{
			m_Guard.Reset();
		}

		if ((PanelSource::BenchPanel == m_Source) && m_App.BenchCableIsConnected() && ((now_ms - m_LastPollMs) >= POLL_INTERVAL_MS))
		{
			AskAsBenchPanel(now_ms);
		}

		if ((now_ms - m_LastRulesMs) >= RULES_INTERVAL_MS)
		{
			m_LastRulesMs = now_ms;
			m_Link.source = m_Source;
			m_Link.panel_alive = m_Listener.Device().PanelIsAlive(now_ms);
			m_Link.request = m_Listener.Device().Request();
			m_Link.health = m_Listener.Health();
			m_App.HeatPumpContact(m_Guard.Outputs().heat_pump_contact);
			m_App.Update(now_ms, m_Link, m_Guard.Outputs().stop);
		}

		const auto& wanted = m_App.Outputs();
		const auto closed = m_Guard.Outputs();
		m_Guard.Check({ now_ms, m_LastRulesMs, m_Link.has_answered, m_Link.last_answer_ms, m_Link.request.water_valid, m_Link.request.water,
			wanted.heat_pump_contact, wanted.gas_demand, wanted.gas_cut_off_closed, closed.heat_pump_contact, closed.gas_contact });
	}

	const char* VirtualBoard::Command(std::string_view text)
	{
		// These belong to a real board.
		if (text.starts_with("stress "))
		{
			return "ok";
		}
		for (const std::string_view name : { "wifi", "pin", "restart", "factory_reset" })
		{
			if (text.substr(0, text.find(' ')) == name)
			{
				return "only a real board can do this";
			}
		}
		return m_App.Command(text);
	}

	std::string_view VirtualBoard::State(uint64_t now_ms)
	{
		constexpr std::string_view START{ "{\"app\":" };
		std::copy(START.begin(), START.end(), m_Buffer.begin());
		auto size = START.size() + m_App.WriteState(std::span(m_Buffer).subspan(START.size()));
		const int written = std::snprintf(m_Buffer.data() + size, m_Buffer.size() - size,
			",\"board\":{\"kind\":\"emulator\",\"version\":\"" HEATER_BRIDGE_VERSION "\",\"up_s\":%llu,\"idle_percent\":0,\"safety_idle_percent\":0,\"free_heap\":0,\"lowest_heap\":0,"
			"\"stress\":false,\"last_reset\":0,\"network\":{\"mode\":\"%s\",\"address\":\"%s\"}}}",
			static_cast<unsigned long long>(now_ms / 1'000), m_Mode.c_str(), m_Address.c_str());
		size += static_cast<std::size_t>(written);
		return { m_Buffer.data(), size };
	}

	std::string_view VirtualBoard::History()
	{
		return { m_Buffer.data(), m_App.WriteHistory(m_Buffer) };
	}

	std::string_view VirtualBoard::Settings()
	{
		return { m_Buffer.data(), m_App.WriteSettings(m_Buffer) };
	}

	std::string_view VirtualBoard::Messages(uint32_t after, uint64_t now_ms)
	{
		return { m_Buffer.data(), m_Log.Write(after, now_ms, m_Buffer) };
	}

}
// namespace HeaterBridge
