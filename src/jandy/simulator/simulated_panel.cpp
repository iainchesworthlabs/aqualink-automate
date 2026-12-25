#include <algorithm>
#include <array>
#include <string>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "messages/jandy_message.h"
#include "messages/jandy_message_constants.h"
#include "messages/jandy_message_ids.h"
#include "messages/serial_adapter/serial_adapter_message_dev_status.h"
#include "simulator/simulated_panel.h"
#include "utility/jandy_checksum.h"
#include "utility/jandy_null_handler.h"

namespace AqualinkAutomate::Simulator
{

	namespace
	{
		using Messages::JandyMessageIds;
		using Bytes = std::vector<std::uint8_t>;

		constexpr std::uint8_t MASTER{ 0x00 };
		constexpr std::uint8_t TOUCH_PANEL{ 0x33 };
		constexpr std::uint8_t ONETOUCH{ 0x41 };
		constexpr std::uint8_t SERIAL_ADAPTER{ 0x48 };
		constexpr std::uint8_t CHLORINATOR{ 0x50 };

		// Addresses that a real controller also tries now and then, and where nothing answers.
		constexpr std::array<std::uint8_t, 6> ABSENT_EQUIPMENT{ 0x08, 0x42, 0x58, 0x60, 0x70, 0x80 };

		constexpr int MISSED_ANSWERS_BEFORE_ABSENT{ 5 };
		constexpr std::chrono::milliseconds STATUS_INTERVAL{ 500 };

		// A browser can stop a page for hours. The pool then goes on from where it was.
		constexpr std::chrono::minutes LONGEST_ADVANCE{ 1 };

		constexpr std::uint8_t STATUS_BYTE_ON{ 0x01 };
		constexpr std::uint8_t STATUS_BYTE_ENABLED{ 0x03 };

		constexpr std::uint8_t ANSWER_ERROR{ 0x02 };
		constexpr std::uint8_t ANSWER_DEVICE{ 0x03 };
		constexpr std::uint8_t COMMAND_OFF{ 0x80 };
		constexpr std::uint8_t COMMAND_ON{ 0x81 };
		constexpr std::uint8_t COMMAND_READY_SETPOINT{ 0x35 };
		constexpr std::uint8_t COMMAND_QUERY{ 0x05 };

		constexpr int SALT_UNITS_PPM{ 100 };

		// Where a reply carries its values.
		constexpr std::size_t REPLY_DESTINATION{ 2 };
		constexpr std::size_t REPLY_COMMAND{ 3 };
		constexpr std::size_t REPLY_TYPE{ 4 };
		constexpr std::size_t REPLY_VALUE{ 5 };

		Bytes Encode(std::uint8_t destination, const Frame& frame)
		{
			Bytes bytes{ Messages::HEADER_BYTE_DLE, Messages::HEADER_BYTE_STX, destination, frame.Command };
			bytes.insert(bytes.end(), frame.Data.begin(), frame.Data.end());
			bytes.push_back(Utility::JandyPacket_CalculateChecksum_FromRange(bytes));
			bytes.push_back(Messages::HEADER_BYTE_DLE);
			bytes.push_back(Messages::HEADER_BYTE_ETX);
			Utility::JandyPacket_NullCharHandler_Serialization(bytes);
			return bytes;
		}

		Bytes Encode(std::uint8_t destination, JandyMessageIds command, Bytes data = {})
		{
			return Encode(destination, Frame{ magic_enum::enum_integer(command), std::move(data) });
		}

		void Append(Bytes& bytes, const Bytes& more)
		{
			bytes.insert(bytes.end(), more.begin(), more.end());
		}

		std::uint8_t Byte(int value)
		{
			return static_cast<std::uint8_t>(value);
		}

		Frame AdapterStatus(Bytes data)
		{
			return { magic_enum::enum_integer(JandyMessageIds::RSSA_DevStatus), std::move(data) };
		}

		Frame StatusPoll(Bytes data)
		{
			return { magic_enum::enum_integer(JandyMessageIds::Status), std::move(data) };
		}

		std::uint8_t HeaterByte(HeaterState state)
		{
			switch (state)
			{
			case HeaterState::Heating: return STATUS_BYTE_ON;
			case HeaterState::Enabled: return STATUS_BYTE_ENABLED;
			case HeaterState::Off:     break;
			}
			return 0x00;
		}

		// The equipment that a Serial Adapter device id stands for.
		std::optional<Equipment> EquipmentFor(std::uint8_t device_id)
		{
			using enum Messages::SerialAdapter_SystemPumpCommands;
			using enum Messages::SerialAdapter_SystemTemperatureCommands;

			if (magic_enum::enum_integer(PUMP) == device_id) { return Equipment::FilterPump; }
			if (magic_enum::enum_integer(SPA) == device_id) { return Equipment::Spa; }
			if (magic_enum::enum_integer(POOLHT) == device_id) { return Equipment::PoolHeat; }
			if (magic_enum::enum_integer(SPAHT) == device_id) { return Equipment::SpaHeat; }

			const int aux = device_id - Messages::SerialAdapterMessage_DevStatus::SERIALADAPTER_AUX_ID_OFFSET;
			if ((aux >= 1) && (aux <= static_cast<int>(AUX_COUNT)))
			{
				return static_cast<Equipment>(static_cast<int>(Equipment::Aux1) + aux - 1);
			}
			return std::nullopt;
		}
	}
	// unnamed namespace

	SimulatedPanel::SimulatedPanel(LocalTimeSource local_time) :
		m_LocalTime(std::move(local_time)),
		m_OneTouch(m_Pool),
		m_OneTouchPanel{ .Address = ONETOUCH },
		m_AdapterPanel{ .Address = SERIAL_ADAPTER }
	{
	}

	SimulatedPool& SimulatedPanel::Pool()
	{
		return m_Pool;
	}

	bool SimulatedPanel::IsBusy(Clock::time_point now) const
	{
		return !m_OneTouchPanel.IsPresent || m_OneTouch.IsInUse(now);
	}

	std::vector<std::uint8_t> SimulatedPanel::NextMessage(Clock::time_point now)
	{
		NoteMissedAnswer();

		const auto elapsed = std::min<Clock::duration>(now - m_LastAdvance.value_or(now), LONGEST_ADVANCE);
		m_LastAdvance = now;
		m_Pool.Advance(elapsed, m_LocalTime());

		// The answer to a Serial Adapter message comes before anything else.
		if (auto answer = std::exchange(m_AdapterAnswer, std::nullopt); answer.has_value())
		{
			return Send(m_AdapterPanel, *answer);
		}

		enum Step : std::size_t { OneTouch, Adapter, OneTouchAgain, Touch, Chlorinator, Absent, STEPS };

		switch (m_Step++ % STEPS)
		{
		case OneTouch:      return PollOneTouch(now);
		case Adapter:       return PollSerialAdapter();
		case OneTouchAgain: return PollOneTouch(now);
		case Touch:         return TalkToTouchPanel(now);
		case Chlorinator:   return TalkToChlorinator();
		default:            return ProbeAbsentEquipment();
		}
	}

	std::vector<std::uint8_t> SimulatedPanel::Send(Panel& panel, const Frame& frame)
	{
		m_AwaitingAnswerFrom = &panel;
		return Encode(panel.Address, frame);
	}

	void SimulatedPanel::NoteMissedAnswer()
	{
		m_AwaitingKey = false;
		if (auto* panel = std::exchange(m_AwaitingAnswerFrom, nullptr); (nullptr != panel) && (++panel->MissedAnswers >= MISSED_ANSWERS_BEFORE_ABSENT))
		{
			panel->IsPresent = false;
		}
	}

	void SimulatedPanel::OnReply(std::span<const std::uint8_t> bytes, Clock::time_point now)
	{
		std::array<std::uint8_t, Messages::JandyMessage::MAXIMUM_PACKET_LENGTH> reply{};
		const auto size = Utility::JandyPacket_NullCharHandler_DeserializationToSpan(bytes, reply);

		if ((size > REPLY_VALUE) && (MASTER == reply[REPLY_DESTINATION]) && (magic_enum::enum_integer(JandyMessageIds::Ack) == reply[REPLY_COMMAND]))
		{
			OnAck(reply[REPLY_TYPE], reply[REPLY_VALUE], now);
		}
	}

	void SimulatedPanel::OnAck(std::uint8_t type, std::uint8_t command, Clock::time_point now)
	{
		auto* panel = std::exchange(m_AwaitingAnswerFrom, nullptr);
		if (nullptr == panel)
		{
			return;
		}

		panel->MissedAnswers = 0;
		const bool was_present = std::exchange(panel->IsPresent, true);

		if (panel == &m_OneTouchPanel)
		{
			if (!was_present)
			{
				m_OneTouch.Restart(now);
			}
			else if (std::exchange(m_AwaitingKey, false) && (0x00 != command))
			{
				m_OneTouch.OnKey(command, now);
			}
			return;
		}

		if (const auto setpoint = std::exchange(m_ReadySetpoint, std::nullopt); setpoint.has_value() && (0x00 == type))
		{
			const bool is_spa = (magic_enum::enum_integer(Messages::SerialAdapter_SystemTemperatureCommands::SPASP) == *setpoint);
			if ((command >= SimulatedPool::MINIMUM_SETPOINT) && (command <= SimulatedPool::MAXIMUM_SETPOINT))
			{
				m_Pool.Setpoint(is_spa ? Equipment::SpaHeat : Equipment::PoolHeat) = command;
			}
			m_AdapterAnswer = AnswerAdapter(*setpoint, COMMAND_QUERY);
			return;
		}

		m_AdapterAnswer = AnswerAdapter(type, command);
	}

	std::vector<std::uint8_t> SimulatedPanel::PollOneTouch(Clock::time_point now)
	{
		if (!m_OneTouchPanel.IsPresent)
		{
			return Send(m_OneTouchPanel, { magic_enum::enum_integer(JandyMessageIds::Probe), {} });
		}
		if (const auto frame = m_OneTouch.NextFrame(now); frame.has_value())
		{
			return Send(m_OneTouchPanel, *frame);
		}

		// A key counts only in the answer to a Status poll, which follows a complete screen.
		m_AwaitingKey = true;
		return Send(m_OneTouchPanel, StatusPoll({ 0x00, 0x00, 0x00, 0x40, 0x44 }));
	}

	std::vector<std::uint8_t> SimulatedPanel::PollSerialAdapter()
	{
		return Send(m_AdapterPanel, m_AdapterPanel.IsPresent ? StatusPoll({ 0x01, 0x10, 0x00, 0x10, 0x00 }) : Frame{ magic_enum::enum_integer(JandyMessageIds::Probe), {} });
	}

	std::vector<std::uint8_t> SimulatedPanel::TalkToTouchPanel(Clock::time_point now)
	{
		Frame message{ magic_enum::enum_integer(JandyMessageIds::IAQ_Poll), {} };
		if (!m_LastStatus.has_value() || ((now - *m_LastStatus) >= STATUS_INTERVAL))
		{
			message = std::exchange(m_SendAuxStatus, !m_SendAuxStatus) ? AuxStatus() : MainStatus();
			if (!m_SendAuxStatus) { m_LastStatus = now; }
		}

		const bool is_poll = (magic_enum::enum_integer(JandyMessageIds::IAQ_Poll) == message.Command);
		auto bytes = Encode(TOUCH_PANEL, message);
		Append(bytes, Encode(MASTER, JandyMessageIds::Ack, { is_poll ? std::uint8_t{ 0x00 } : message.Command, 0x00 }));
		return bytes;
	}

	std::vector<std::uint8_t> SimulatedPanel::TalkToChlorinator() const
	{
		auto bytes = Encode(CHLORINATOR, JandyMessageIds::AQUARITE_Percent, { Byte(m_Pool.ChlorinatorOutput()) });
		Append(bytes, Encode(MASTER, JandyMessageIds::AQUARITE_PPM, { Byte(SimulatedPool::SALT_PPM / SALT_UNITS_PPM), 0x00, 0x00, 0x00 }));
		return bytes;
	}

	std::vector<std::uint8_t> SimulatedPanel::ProbeAbsentEquipment()
	{
		return Encode(ABSENT_EQUIPMENT[m_NextProbe++ % ABSENT_EQUIPMENT.size()], JandyMessageIds::Probe);
	}

	std::optional<Frame> SimulatedPanel::AnswerAdapter(std::uint8_t type, std::uint8_t value)
	{
		using enum Messages::SerialAdapter_SystemConfigurationStatuses;
		using enum Messages::SerialAdapter_SystemTemperatureCommands;

		if (0x00 == type)
		{
			// {0, 0} means that the adapter has nothing to say, but {0, 5} asks for the model.
			if (0x00 == value) { return std::nullopt; }
			if (COMMAND_QUERY == value) { return AdapterStatus({ 0x00, 0x19, 0x78, 0x00 }); }
			return DeviceState(value);
		}

		if ((COMMAND_ON == type) || (COMMAND_OFF == type))
		{
			if (const auto equipment = EquipmentFor(value); equipment.has_value())
			{
				m_Pool.Switch(*equipment, COMMAND_ON == type);
			}
			return DeviceState(value);
		}

		const bool is_setpoint = (magic_enum::enum_integer(POOLSP) == type) || (magic_enum::enum_integer(SPASP) == type);
		if (is_setpoint && (COMMAND_READY_SETPOINT == value))
		{
			m_ReadySetpoint = type;
			return Frame{ magic_enum::enum_integer(JandyMessageIds::RSSA_DevReady), { type } };
		}

		const auto temperature = [type](int degrees) { return AdapterStatus({ type, 0x01, Byte(degrees), 0x00 }); };
		const bool is_spa = m_Pool.IsOn(Equipment::Spa);

		switch (type)
		{
		case magic_enum::enum_integer(OPTIONS): return AdapterStatus({ type, 0x00, 0x00, 0x00 });
		case magic_enum::enum_integer(OPMODE):  return AdapterStatus({ type, 0x00, magic_enum::enum_integer(Messages::SerialAdapter_SCS_OpModes::Auto), 0x00 });
		case magic_enum::enum_integer(VBAT):    return AdapterStatus({ type, 0x02, 0x67, 0x00 });
		case magic_enum::enum_integer(SALT):    return AdapterStatus({ type, Byte(SimulatedPool::SALT_PPM >> 8), Byte(SimulatedPool::SALT_PPM & 0xFF), 0x00 });
		case magic_enum::enum_integer(UNITS):   return AdapterStatus({ type, 0x00, STATUS_BYTE_ON, 0x00 });
		case magic_enum::enum_integer(POOLSP):  return temperature(m_Pool.Setpoint(Equipment::PoolHeat));
		case magic_enum::enum_integer(SPASP):   return temperature(m_Pool.Setpoint(Equipment::SpaHeat));
		case magic_enum::enum_integer(AIRTMP):  return temperature(m_Pool.AirTemperature());
		case magic_enum::enum_integer(POOLTMP): return temperature(is_spa ? 0 : m_Pool.WaterTemperature().value_or(0));
		case magic_enum::enum_integer(SPATMP):  return temperature(is_spa ? m_Pool.WaterTemperature().value_or(0) : 0);
		default:                                return AdapterStatus({ ANSWER_ERROR, 0x00, type, 0x00 });
		}
	}

	Frame SimulatedPanel::DeviceState(std::uint8_t device_id) const
	{
		const auto equipment = EquipmentFor(device_id);
		if (!equipment.has_value())
		{
			return AdapterStatus({ ANSWER_ERROR, 0x00, device_id, 0x00 });
		}
		return AdapterStatus({ ANSWER_DEVICE, 0x00, m_Pool.IsOn(*equipment) ? STATUS_BYTE_ON : std::uint8_t{ 0x00 }, device_id });
	}

	Frame SimulatedPanel::MainStatus() const
	{
		// The ids name the values that follow: pump, pool heat, spa, spa heat, pool and spa
		// setpoint, air and water temperature.  Without flow there is no water temperature.
		Bytes data{ 0x00, 0x01, 0x02, 0x03, 0x05, 0x06, 0x07 };
		const auto water = m_Pool.WaterTemperature();
		if (water.has_value()) { data.push_back(0x08); }
		data.insert(data.begin(), Byte(static_cast<int>(data.size())));

		data.push_back(m_Pool.IsOn(Equipment::FilterPump) ? STATUS_BYTE_ON : std::uint8_t{ 0x00 });
		data.push_back(HeaterByte(m_Pool.Heater(Equipment::PoolHeat)));
		data.push_back(m_Pool.IsOn(Equipment::Spa) ? STATUS_BYTE_ON : std::uint8_t{ 0x00 });
		data.push_back(HeaterByte(m_Pool.Heater(Equipment::SpaHeat)));

		const auto add_temperature = [&data](int degrees)
		{
			data.push_back(0x00);
			data.push_back(Byte(degrees));
		};
		add_temperature(m_Pool.Setpoint(Equipment::PoolHeat));
		add_temperature(m_Pool.Setpoint(Equipment::SpaHeat));
		add_temperature(m_Pool.AirTemperature());
		if (water.has_value()) { add_temperature(*water); }

		return { magic_enum::enum_integer(JandyMessageIds::IAQ_MainStatus), std::move(data) };
	}

	Frame SimulatedPanel::AuxStatus() const
	{
		Bytes data{ Byte(AUX_COUNT) };
		for (std::size_t aux = 1; aux <= AUX_COUNT; ++aux) { data.push_back(static_cast<std::uint8_t>(aux)); }

		for (std::size_t aux = 0; aux < AUX_COUNT; ++aux)
		{
			const auto equipment = static_cast<Equipment>(static_cast<std::size_t>(Equipment::Aux1) + aux);
			const auto name = SimulatedPool::Name(equipment);
			data.insert(data.end(), { m_Pool.IsOn(equipment) ? STATUS_BYTE_ON : std::uint8_t{ 0x00 }, 0x01, 0x00, 0x00, static_cast<std::uint8_t>(name.size()) });
			data.insert(data.end(), name.begin(), name.end());
		}
		return { magic_enum::enum_integer(JandyMessageIds::IAQ_AuxStatus), std::move(data) };
	}

}
// namespace AqualinkAutomate::Simulator
