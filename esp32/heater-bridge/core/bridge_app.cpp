#include "bridge_app.h"

#include <algorithm>
#include <charconv>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace HeaterBridge
{

	namespace
	{
		constexpr const char* OK{ "ok" };

		class TextWriter
		{
		public:
			explicit TextWriter(std::span<char> buffer) : m_Buffer(buffer) {}

			[[gnu::format(printf, 2, 3)]] void Add(const char* format, ...)
			{
				if (m_IsFull)
				{
					return;
				}

				va_list arguments;
				va_start(arguments, format);
				const int written = std::vsnprintf(m_Buffer.data() + m_Size, m_Buffer.size() - m_Size, format, arguments);
				va_end(arguments);

				if ((0 > written) || (static_cast<std::size_t>(written) >= (m_Buffer.size() - m_Size)))
				{
					m_IsFull = true;
					return;
				}
				m_Size += static_cast<std::size_t>(written);
			}

			std::size_t Size() const { return m_IsFull ? 0 : m_Size; }

		private:
			std::span<char> m_Buffer;
			std::size_t m_Size{ 0 };
			bool m_IsFull{ false };
		};

		const char* Bool(bool value)
		{
			return value ? "true" : "false";
		}

		// Tenths as JSON text, without floating point.
		struct Tenths
		{
			explicit Tenths(int value)
			{
				const int size = std::abs(value);
				std::snprintf(text.data(), text.size(), "%s%d.%d", (value < 0) ? "-" : "", size / 10, size % 10);
			}
			explicit Tenths(float value) : Tenths(static_cast<int>(value * 10.0F + 0.5F)) {}

			std::array<char, 16> text{};
		};

		const char* Name(SpaHeater value)
		{
			switch (value)
			{
			case SpaHeater::HeatPumpOnly: return "heat_pump";
			case SpaHeater::GasOnly: return "gas";
			case SpaHeater::Automatic: break;
			}
			return "automatic";
		}

		const char* Name(SessionChoice value)
		{
			switch (value)
			{
			case SessionChoice::HeatFaster: return "faster";
			case SessionChoice::NoGas: return "no_gas";
			case SessionChoice::None: break;
			}
			return "none";
		}

		const char* Name(GasReason value)
		{
			switch (value)
			{
			case GasReason::SetPoint: return "set_point";
			case GasReason::ColdSpa: return "cold_spa";
			case GasReason::SlowHeatPump: return "slow_pump";
			case GasReason::HeatFaster: return "faster";
			case GasReason::GasChosen: return "chosen";
			case GasReason::HeatPumpFailed: return "takeover";
			case GasReason::HeatPumpLimit: return "pump_limit";
			case GasReason::NotNeeded: break;
			}
			return "none";
		}

		const char* Name(PanelSource value)
		{
			switch (value)
			{
			case PanelSource::BenchPanel: return "bench";
			case PanelSource::UsbBridge: return "usb";
			case PanelSource::AquaLink: break;
			}
			return "link";
		}

		const char* Name(MockGasHeater::State value)
		{
			switch (value)
			{
			case MockGasHeater::State::Purge: return "purge";
			case MockGasHeater::State::Ignition: return "ignition";
			case MockGasHeater::State::Firing: return "firing";
			case MockGasHeater::State::FanCooldown: return "fan_cooldown";
			case MockGasHeater::State::Lockout: return "lockout";
			case MockGasHeater::State::Off: break;
			}
			return "off";
		}

		struct NamedHeatPumpFault
		{
			std::string_view name;
			MockHeatPump::Fault fault;
		};

		constexpr std::array<NamedHeatPumpFault, 5> HEAT_PUMP_FAULTS
		{ {
			{ "none", MockHeatPump::Fault::None },
			{ "refrigerant", MockHeatPump::Fault::LowRefrigerant },
			{ "sensor", MockHeatPump::Fault::WaterSensorOpen },
			{ "no_start", MockHeatPump::Fault::DoesNotStart },
			{ "no_data", MockHeatPump::Fault::NoData },
		} };

		struct NamedGasFault
		{
			std::string_view name;
			MockGasHeater::Fault fault;
		};

		constexpr std::array<NamedGasFault, 4> GAS_FAULTS
		{ {
			{ "none", MockGasHeater::Fault::None },
			{ "no_ignition", MockGasHeater::Fault::NoIgnition },
			{ "high_limit", MockGasHeater::Fault::HighLimit },
			{ "no_data", MockGasHeater::Fault::NoData },
		} };

		void WriteLatency(TextWriter& json, const char* name, const LatencyStats& stats)
		{
			json.Add("\"%s\":{\"count\":%lu,\"min_us\":%lu,\"avg_us\":%lu,\"max_us\":%lu,\"counts\":[", name,
				static_cast<unsigned long>(stats.Total()), static_cast<unsigned long>(stats.ShortestUs()),
				static_cast<unsigned long>(stats.AverageUs()), static_cast<unsigned long>(stats.LongestUs()));
			const char* separator = "";
			for (const auto count : stats.Counts())
			{
				json.Add("%s%lu", separator, static_cast<unsigned long>(count));
				separator = ",";
			}
			json.Add("]}");
		}
	}

	BridgeApp::BridgeApp(const StoredSettings& settings, PanelSource source) :
		m_Settings(((StoredSettings::CURRENT_VERSION == settings.version) && settings.boost.IsValid()) ? settings : StoredSettings{}),
		m_Controller(0),
		m_Source(source)
	{
		m_Controller.Settings(m_Settings.boost);
		Record("started");
	}

	void BridgeApp::Record(const char* code)
	{
		m_Events[m_EventCount % m_Events.size()] = { m_AppMs, code };
		++m_EventCount;
	}

	void BridgeApp::Update(uint64_t real_ms, const LinkSnapshot& link, SafetyStop safety_stop)
	{
		m_AppMs += (real_ms - m_RealMs) * m_Speed;
		m_RealMs = real_ms;
		m_Link = link;

		// Just after a change of the source, the facts are still those of the old one.
		if (m_Link.source != m_Source)
		{
			m_Link = {};
		}

		const auto& request = m_Link.request;
		const float water = static_cast<float>(request.water) / 10.0F;
		m_WaterFlows = m_Link.panel_alive && request.water_valid;

		ControllerInputs inputs;
		inputs.now_ms = m_AppMs;

		// A panel that got no answers takes its own heater relay back. So a request counts only while
		// the replies reach the panel, and not the old one from before a pause.
		const bool is_answered = m_Link.has_answered && ((m_RealMs - m_Link.last_answer_ms) < JxiDevice::PANEL_TIMEOUT_MS);
		inputs.panel_alive = m_Link.panel_alive && MayAnswer() && is_answered;
		if (m_LastServed && !inputs.panel_alive)
		{
			m_StopAfterMs = static_cast<uint32_t>(m_RealMs - m_Link.last_answer_ms);
		}
		m_LastServed = inputs.panel_alive;
		inputs.request = request;
		inputs.heat_pump = m_HeatPump.Reading();
		inputs.gas = m_Gas.Reading();

		if ((safety_stop != m_SafetyStop) && (SafetyStop::None != safety_stop))
		{
			Record(HeaterBridge::Name(safety_stop));
		}
		m_SafetyStop = safety_stop;
		inputs.safety_stop = (SafetyStop::None != safety_stop);

		const auto& outputs = m_Controller.Update(inputs);
		m_Contact = m_RealContact.value_or(outputs.heat_pump_contact);

		m_HeatPump.Update(m_Contact, m_WaterFlows, water, m_AppMs);
		m_Gas.Update(outputs.gas_demand, outputs.gas_set_point, outputs.gas_cut_off_closed, m_WaterFlows, water, m_AppMs);
		m_Bench.Update(m_HeatPump.HeatW() + m_Gas.HeatW(), std::max(m_Settings.spa_litres, 500), m_AppMs);

		RecordChanges();

		if ((m_AppMs - m_LastHistoryMs) >= HISTORY_STEP_MS)
		{
			m_LastHistoryMs = m_AppMs;
			auto& point = m_History[m_HistoryCount % m_History.size()];
			point.water = static_cast<int16_t>(request.water);
			point.flags = static_cast<uint8_t>((m_HeatPump.IsRunning() ? 1 : 0) | ((0.0F < m_Gas.HeatW()) ? 2 : 0) | (m_WaterFlows ? 4 : 0));
			++m_HistoryCount;
		}
	}

	void BridgeApp::RecordChanges()
	{
		const auto& outputs = m_Controller.Outputs();

		const auto record_change = [this](bool& last, bool now, const char* on_code, const char* off_code)
		{
			if (last != now)
			{
				Record(now ? on_code : off_code);
				last = now;
			}
		};

		record_change(m_LastAlive, m_Link.panel_alive, "panel_found", "panel_lost");
		record_change(m_LastContact, outputs.heat_pump_contact, "heat_pump_on", "heat_pump_off");
		record_change(m_LastGas, outputs.gas_demand, "gas_on", "gas_off");

		struct AlertCode
		{
			uint8_t alert;
			const char* code;
		};
		static constexpr std::array<AlertCode, 7> CODES
		{ {
			{ Alert::HEAT_PUMP_NOT_RUNNING, "heat_pump_not_running" },
			{ Alert::GAS_LOCKED_OUT, "gas_locked_out" },
			{ Alert::GAS_SILENT, "gas_silent" },
			{ Alert::BOOST_TOO_LONG, "boost_too_long" },
			{ Alert::HEAT_PUMP_FAULT, "heat_pump_fault" },
			{ Alert::TAKEOVER, "takeover" },
			{ Alert::NO_HEAT, "no_heat" },
		} };

		const auto appeared = static_cast<uint8_t>(outputs.alerts & ~m_LastAlerts);
		for (const auto& entry : CODES)
		{
			if (0 != (appeared & entry.alert))
			{
				Record(entry.code);
			}
		}
		m_LastAlerts = outputs.alerts;
	}

	int BridgeApp::MinutesToReady() const
	{
		const auto& request = m_Link.request;
		const float heat_w = m_HeatPump.HeatW() + m_Gas.HeatW();
		const int missing = request.spa_set_point - request.water;
		if ((0 == m_Settings.spa_litres) || !m_WaterFlows || !request.spa_active || (0.0F >= heat_w) || (0 >= missing))
		{
			return -1;
		}

		const float joules = (static_cast<float>(missing) / 10.0F) * static_cast<float>(m_Settings.spa_litres) * 4'186.0F;
		return static_cast<int>(joules / heat_w / 60.0F) + 1;
	}

	bool BridgeApp::TakeSettingsChanged()
	{
		return std::exchange(m_SettingsChanged, false);
	}

	bool BridgeApp::TakeLinkReset()
	{
		return std::exchange(m_LinkReset, false);
	}

	bool BridgeApp::TakeSafetyReset()
	{
		return std::exchange(m_SafetyReset, false);
	}

	const char* BridgeApp::Command(std::string_view text)
	{
		// "name value". Every command has one word and at most one value.
		const auto space = text.find(' ');
		const auto name = text.substr(0, space);
		const auto value = (std::string_view::npos == space) ? std::string_view{} : text.substr(space + 1);

		int number = 0;
		const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
		const bool is_number = (std::errc{} == parsed.ec) && (parsed.ptr == (value.data() + value.size())) && !value.empty();
		const bool is_switch = is_number && ((0 == number) || (1 == number));

		const auto change_boost = [this](auto&& change) -> const char*
		{
			auto boost = m_Settings.boost;
			change(boost);
			if (!boost.IsValid())
			{
				return "value is out of range";
			}
			m_Settings.boost = boost;
			m_Controller.Settings(boost);
			m_SettingsChanged = true;
			return OK;
		};

		if (("gas_from" == name) && is_number)
		{
			return change_boost([=](BoostSettings& boost) { boost.gas_from_set_point = number; });
		}
		if (("gas_colder" == name) && is_number)
		{
			return change_boost([=](BoostSettings& boost) { boost.gas_when_colder_by = number; });
		}
		if (("longest_boost" == name) && is_number)
		{
			return change_boost([=](BoostSettings& boost) { boost.longest_boost_minutes = number; });
		}
		if (("heat_pump_limit" == name) && is_number)
		{
			return change_boost([=](BoostSettings& boost) { boost.heat_pump_limit = number; });
		}
		if (("longest_warm_up" == name) && is_number)
		{
			return change_boost([=](BoostSettings& boost) { boost.longest_warm_up_minutes = number; });
		}
		if (("takeover" == name) && is_switch)
		{
			return change_boost([=](BoostSettings& boost) { boost.use_other_heater_on_fault = (1 == number); });
		}
		if ("spa_heater" == name)
		{
			for (const auto choice : { SpaHeater::Automatic, SpaHeater::HeatPumpOnly, SpaHeater::GasOnly })
			{
				if (value == Name(choice))
				{
					return change_boost([=](BoostSettings& boost) { boost.spa_heater = choice; });
				}
			}
			return "unknown heater";
		}
		if ("session" == name)
		{
			for (const auto choice : { SessionChoice::None, SessionChoice::HeatFaster, SessionChoice::NoGas })
			{
				if (value == Name(choice))
				{
					if ((SessionChoice::None != choice) && !(m_WaterFlows && m_Link.request.spa_active))
					{
						return "the spa is not on";
					}
					m_Controller.Choose(choice);
					return OK;
				}
			}
			return "unknown choice";
		}
		if (("spa_litres" == name) && is_number)
		{
			if ((0 != number) && ((200 > number) || (20'000 < number)))
			{
				return "value is out of range";
			}
			m_Settings.spa_litres = number;
			m_SettingsChanged = true;
			return OK;
		}
		if (("answer" == name) && is_switch)
		{
			if ((1 == number) && (0 < m_Link.health.other_answers))
			{
				return "another heater already answers at this address";
			}
			if (PanelSource::AquaLink == m_Source)
			{
				m_Settings.may_answer = (1 == number);
				m_SettingsChanged = true;
			}
			else
			{
				m_DemoMayAnswer = (1 == number);
			}
			Record(MayAnswer() ? "answer_on" : "answer_off");
			return OK;
		}
		if (("profiling" == name) && is_switch)
		{
			m_Settings.profiling = (1 == number);
			m_SettingsChanged = true;
			return OK;
		}
		if ("reset_gas" == name)
		{
			m_Controller.ResetGas();
			Record("gas_reset");
			return OK;
		}
		if ("name" == name)
		{
			const bool is_plain = std::all_of(value.begin(), value.end(), [](char letter) { return (' ' <= letter) && ('~' >= letter) && ('"' != letter) && ('\\' != letter); });
			if (value.empty() || (value.size() >= m_Settings.name.size()) || !is_plain)
			{
				return "the name must have 1 to 24 plain characters";
			}
			m_Settings.name = {};
			std::copy(value.begin(), value.end(), m_Settings.name.begin());
			m_SettingsChanged = true;
			return OK;
		}
		if ("reset_safety" == name)
		{
			m_SafetyReset = true;
			Record("safety_reset");
			return OK;
		}
		if ("reset_link" == name)
		{
			m_LinkReset = true;
			return OK;
		}

		// The rest is for the demonstration.
		if ("source" == name)
		{
			for (const auto source : { PanelSource::AquaLink, PanelSource::BenchPanel, PanelSource::UsbBridge })
			{
				if (value == Name(source))
				{
					if ((PanelSource::AquaLink == source) != (PanelSource::AquaLink == m_Source))
					{
						m_Speed = 1;
						m_DemoMayAnswer = false;
					}
					m_Source = source;
					m_LinkReset = true;
					return OK;
				}
			}
			return "unknown source";
		}
		if (("speed" == name) && is_number)
		{
			if ((1 > number) || (120 < number))
			{
				return "value is out of range";
			}
			if ((1 != number) && (PanelSource::AquaLink == m_Source))
			{
				return "only the small panel can run faster";
			}
			m_Speed = static_cast<uint32_t>(number);
			return OK;
		}
		if (("bench_spa" == name) && is_switch)
		{
			m_Bench.SpaMode(1 == number, m_AppMs);
			return OK;
		}
		if (("bench_spa_heat" == name) && is_switch)
		{
			m_Bench.SpaHeat(1 == number);
			return OK;
		}
		if (("bench_pool_heat" == name) && is_switch)
		{
			m_Bench.PoolHeat(1 == number);
			return OK;
		}
		if (("bench_cable" == name) && is_switch)
		{
			m_BenchCable = (1 == number);
			return OK;
		}
		if (("bench_set_point" == name) && is_number)
		{
			if ((15 > number) || (41 < number))
			{
				return "value is out of range";
			}
			m_Bench.SpaSetPoint(number);
			return OK;
		}
		if (("bench_water" == name) && is_number)
		{
			if ((5 > number) || (41 < number))
			{
				return "value is out of range";
			}
			m_Bench.Water(static_cast<float>(number));
			return OK;
		}
		if (("heat_pump_output" == name) && is_number)
		{
			if ((10 > number) || (100 < number))
			{
				return "value is out of range";
			}
			m_HeatPump.Output(static_cast<float>(number) / 100.0F);
			return OK;
		}
		if ("heat_pump_fault" == name)
		{
			for (const auto& entry : HEAT_PUMP_FAULTS)
			{
				if (value == entry.name)
				{
					m_HeatPump.InjectFault(entry.fault);
					return OK;
				}
			}
			return "unknown fault";
		}
		if ("gas_fault" == name)
		{
			for (const auto& entry : GAS_FAULTS)
			{
				if (value == entry.name)
				{
					m_Gas.InjectFault(entry.fault);
					return OK;
				}
			}
			return "unknown fault";
		}

		return "unknown command";
	}

	std::size_t BridgeApp::WriteState(std::span<char> buffer) const
	{
		TextWriter json(buffer);
		const auto& outputs = m_Controller.Outputs();
		const auto& request = m_Link.request;
		const auto& boost = m_Settings.boost;
		const auto alert = [&outputs](uint8_t mask) { return Bool(0 != (outputs.alerts & mask)); };

		const auto heat_pump_fault = std::find_if(HEAT_PUMP_FAULTS.begin(), HEAT_PUMP_FAULTS.end(), [this](const auto& entry) { return entry.fault == m_HeatPump.ActiveFault(); });
		const auto gas_fault = std::find_if(GAS_FAULTS.begin(), GAS_FAULTS.end(), [this](const auto& entry) { return entry.fault == m_Gas.ActiveFault(); });

		json.Add("{\"name\":\"%s\",\"safety\":\"%s\",", m_Settings.name.data(), HeaterBridge::Name(m_SafetyStop));
		json.Add("\"now_s\":%lu,\"panel\":{\"alive\":%s,\"pool\":%s,\"spa\":%s,\"heat_wanted\":%s,\"water_valid\":%s,\"water\":%s,\"spa_set_point\":%s,\"pool_set_point\":%s},",
			static_cast<unsigned long>(m_AppMs / 1000), Bool(m_Link.panel_alive), Bool(request.pool_active), Bool(request.spa_active), Bool(request.heat_wanted), Bool(request.water_valid),
			Tenths(request.water).text.data(), Tenths(request.spa_set_point).text.data(), Tenths(request.pool_set_point).text.data());

		json.Add("\"report\":{\"heating\":%s,\"off_line\":%s,\"faults\":%u},", Bool(outputs.report.heating), Bool(outputs.report.off_line), outputs.report.faults);

		const auto heat_pump = m_HeatPump.Reading();
		json.Add("\"heat_pump\":{\"wanted\":%s,\"contact\":%s,\"responding\":%s,\"running\":%s,\"power_w\":%d,\"water_in\":%s,\"water_out\":%s,\"starts\":%lu,\"run_s\":%lu},",
			Bool(outputs.heat_pump_contact), Bool(m_Contact), Bool(heat_pump.responding), Bool(heat_pump.running), static_cast<int>(m_HeatPump.PowerW()),
			Tenths(m_HeatPump.WaterIn()).text.data(), Tenths(m_HeatPump.WaterOut()).text.data(),
			static_cast<unsigned long>(m_HeatPump.Starts()), static_cast<unsigned long>(m_HeatPump.RunSeconds()));

		json.Add("\"gas\":{\"wanted\":%s,\"reason\":\"%s\",\"cut_off_closed\":%s,\"responding\":%s,\"state\":\"%s\",\"set_point\":%s,\"water_in\":%s,\"water_out\":%s,\"ignitions\":%lu},",
			Bool(outputs.gas_demand), Name(outputs.gas_reason), Bool(outputs.gas_cut_off_closed), Bool(m_Gas.Reading().responding), Name(m_Gas.CurrentState()),
			Tenths(outputs.gas_set_point).text.data(), Tenths(m_Gas.WaterIn()).text.data(), Tenths(m_Gas.WaterOut()).text.data(), static_cast<unsigned long>(m_Gas.Ignitions()));

		json.Add("\"ready_min\":%d,\"restart_wait_s\":%lu,\"session\":\"%s\",", MinutesToReady(), static_cast<unsigned long>(outputs.restart_wait_s), Name(m_Controller.Choice()));

		json.Add("\"alerts\":{\"heat_pump_not_running\":%s,\"heat_pump_fault\":%s,\"gas_locked_out\":%s,\"gas_silent\":%s,\"boost_too_long\":%s,\"takeover\":%s,\"no_heat\":%s,\"pump_limit\":%s},",
			alert(Alert::HEAT_PUMP_NOT_RUNNING), alert(Alert::HEAT_PUMP_FAULT), alert(Alert::GAS_LOCKED_OUT), alert(Alert::GAS_SILENT), alert(Alert::BOOST_TOO_LONG), alert(Alert::TAKEOVER), alert(Alert::NO_HEAT), alert(Alert::HEAT_PUMP_LIMIT));

		json.Add("\"settings\":{\"spa_heater\":\"%s\",\"takeover\":%s,\"gas_from\":%d,\"gas_colder\":%d,\"longest_boost\":%d,\"heat_pump_limit\":%d,\"longest_warm_up\":%d,\"spa_litres\":%d,\"answer\":%s,\"profiling\":%s},",
			Name(boost.spa_heater), Bool(boost.use_other_heater_on_fault), boost.gas_from_set_point, boost.gas_when_colder_by, boost.longest_boost_minutes, boost.heat_pump_limit, boost.longest_warm_up_minutes,
			m_Settings.spa_litres, Bool(MayAnswer()), Bool(m_Settings.profiling));

		const auto& health = m_Link.health;
		json.Add("\"link\":{\"good\":%lu,\"damaged\":%lu,\"polls\":%lu,\"other_answers\":%lu,\"sent\":%lu,\"dropped\":%lu,\"bench_no_reply\":%lu,\"stop_after_ms\":%lu,",
			static_cast<unsigned long>(health.good_frames), static_cast<unsigned long>(health.damaged_frames), static_cast<unsigned long>(health.heater_polls),
			static_cast<unsigned long>(health.other_answers), static_cast<unsigned long>(m_Link.replies_sent), static_cast<unsigned long>(m_Link.replies_dropped), static_cast<unsigned long>(m_Link.bench_no_reply), static_cast<unsigned long>(m_StopAfterMs));
		WriteLatency(json, "reply", m_Link.reply);
		json.Add(",");
		WriteLatency(json, "wire", m_Link.wire);

		json.Add("},\"bench\":{\"source\":\"%s\",\"speed\":%lu,\"spa\":%s,\"spa_heat\":%s,\"pool_heat\":%s,\"set_point\":%d,\"cable\":%s,\"cooling_down\":%s,\"sees_heating\":%s,\"sees_off_line\":%s,\"sees_faults\":%u,\"heat_pump_fault\":\"%.*s\",\"gas_fault\":\"%.*s\"},",
			Name(m_Source), static_cast<unsigned long>(m_Speed), Bool(m_Bench.IsSpaMode()), Bool(m_Bench.IsSpaHeat()), Bool(m_Bench.IsPoolHeat()),
			m_Bench.SpaSetPoint(), Bool(m_BenchCable), Bool(m_Bench.IsCoolingDown()), Bool(m_Bench.SeesHeating()), Bool(m_Bench.SeesOffLine()), m_Bench.SeesFaults(),
			static_cast<int>(heat_pump_fault->name.size()), heat_pump_fault->name.data(), static_cast<int>(gas_fault->name.size()), gas_fault->name.data());

		json.Add("\"events\":[");
		const auto event_count = std::min(m_EventCount, m_Events.size());
		for (std::size_t i = 0; i < event_count; ++i)
		{
			const auto& event = m_Events[(m_EventCount - 1 - i) % m_Events.size()];
			json.Add("%s[%lu,\"%s\"]", (0 == i) ? "" : ",", static_cast<unsigned long>(event.at_ms / 1000), event.code);
		}
		json.Add("]}");

		return json.Size();
	}

	std::size_t BridgeApp::WriteSettings(std::span<char> buffer) const
	{
		const auto& boost = m_Settings.boost;
		TextWriter text(buffer);
		text.Add("name %s\nspa_heater %s\ntakeover %d\n", m_Settings.name.data(), Name(boost.spa_heater), boost.use_other_heater_on_fault ? 1 : 0);
		text.Add("gas_from %d\ngas_colder %d\nlongest_warm_up %d\nlongest_boost %d\nheat_pump_limit %d\n",
			boost.gas_from_set_point, boost.gas_when_colder_by, boost.longest_warm_up_minutes, boost.longest_boost_minutes, boost.heat_pump_limit);
		text.Add("spa_litres %d\nprofiling %d\n", m_Settings.spa_litres, m_Settings.profiling ? 1 : 0);
		return text.Size();
	}

	std::size_t BridgeApp::WriteHistory(std::span<char> buffer) const
	{
		TextWriter json(buffer);
		json.Add("{\"step_s\":%lu,\"points\":[", static_cast<unsigned long>(HISTORY_STEP_MS / 1000));

		const auto count = std::min(m_HistoryCount, m_History.size());
		for (std::size_t i = 0; i < count; ++i)
		{
			const auto& point = m_History[(m_HistoryCount - count + i) % m_History.size()];
			json.Add("%s[%d,%u]", (0 == i) ? "" : ",", point.water, point.flags);
		}
		json.Add("]}");

		return json.Size();
	}

}
// namespace HeaterBridge
