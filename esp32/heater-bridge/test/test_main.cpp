#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "bridge_app.h"
#include "link_mux.h"

using namespace HeaterBridge;

namespace
{
	int failures{ 0 };

	void Check(bool is_true, const char* text, int line)
	{
		if (!is_true)
		{
			++failures;
			std::printf("  FAILED, line %d: %s\n", line, text);
		}
	}

#define CHECK(condition) Check((condition), #condition, __LINE__)

	constexpr uint64_t SECOND{ 1'000 };
	constexpr uint64_t MINUTE{ 60 * SECOND };

	std::vector<JandyFrame> Decode(JandyFrameDecoder& decoder, const std::vector<uint8_t>& bytes)
	{
		std::vector<JandyFrame> frames;
		for (const auto byte : bytes)
		{
			if (decoder.Push(byte))
			{
				frames.push_back(decoder.Frame());
			}
		}
		return frames;
	}

	std::vector<uint8_t> Bytes(const WireBytes& wire)
	{
		return { wire.View().begin(), wire.View().end() };
	}

	// Runs the controller with both mock heaters and a request that the test sets.
	struct Rig
	{
		uint64_t now_ms{ 0 };
		HeatController controller{ 0 };
		MockHeatPump heat_pump{};
		MockGasHeater gas{};
		PanelRequest request{};
		bool panel_alive{ true };
		bool water_flows{ true };

		// Most tests look at the other rules, so the limit of the heat pump is out of their way.
		Rig()
		{
			controller.Settings({ SpaHeater::Automatic, true, 39, 8, 120, 40 });
			heat_pump.OwnSetPoint(41.0F);
		}

		void Run(uint64_t duration_ms)
		{
			for (const auto end = now_ms + duration_ms; now_ms < end; now_ms += SECOND)
			{
				const auto& outputs = controller.Update({ now_ms, panel_alive, request, heat_pump.Reading(), gas.Reading() });
				const float water = static_cast<float>(request.water) / 10.0F;
				heat_pump.Update(outputs.heat_pump_contact, water_flows, water, now_ms);
				gas.Update(outputs.gas_demand, outputs.gas_set_point, outputs.gas_cut_off_closed, water_flows, water, now_ms);
			}
		}

		void Spa(int water, int set_point, bool heat = true)
		{
			request = { false, true, heat, true, 300, set_point, water };
		}

		const ControllerOutputs& Out() const { return controller.Outputs(); }
		bool Burns() const { return gas.Reading().firing; }
	};

	void RepliesMatchTheRecordedMessages()
	{
		// Requests from Jandy's emulator and replies of a real JXi, as the AqualinkD notes record them.
		JandyFrameDecoder decoder;
		JxiDevice device;

		const auto heat = Decode(decoder, { 0x10, 0x02, 0x68, 0x0C, 0x19, 0x55, 0x66, 0x4F, 0xA9, 0x10, 0x03 });
		CHECK(1 == heat.size());
		const auto reply = device.OnFrame(heat.at(0), { true, false, 0 }, 100);
		CHECK(reply && (Bytes(*reply) == std::vector<uint8_t>{ 0x10, 0x02, 0x00, 0x0D, 0x08, 0x00, 0x00, 0x27, 0x10, 0x03 }));
		CHECK(device.Request().heat_wanted && device.Request().pool_active && !device.Request().spa_active);
		CHECK(294 == device.Request().pool_set_point);
		CHECK(389 == device.Request().spa_set_point);
		CHECK(261 == device.Request().water);

		const auto high_limit = device.OnFrame(heat.at(0), { true, false, JxiFault::HIGH_LIMIT }, 100);
		CHECK(high_limit && (Bytes(*high_limit) == std::vector<uint8_t>{ 0x10, 0x02, 0x00, 0x0D, 0x08, 0x00, 0x10, 0x00, 0x37, 0x10, 0x03 }));

		const auto probe = Decode(decoder, { 0x10, 0x02, 0x68, 0x00, 0x7A, 0x10, 0x03 });
		CHECK(1 == probe.size());
		const auto ack = device.OnFrame(probe.at(0), {}, 200);
		CHECK(ack && (Bytes(*ack) == std::vector<uint8_t>{ 0x10, 0x02, 0x00, 0x01, 0x00, 0x00, 0x13, 0x10, 0x03 }));
	}

	void CelsiusRequestIsRead()
	{
		// Spa heater on, set points 26 and 38, water 22: 0C 1E 1A 26 16 in the emulator.
		JxiDevice device;
		JandyFrame frame{ 0x68, 0x0C, { 0x1E, 0x1A, 0x26, 0x16 }, 4 };
		CHECK(device.OnFrame(frame, {}, 0).has_value());
		CHECK(device.Request().spa_active && device.Request().heat_wanted && device.Request().water_valid);
		CHECK((380 == device.Request().spa_set_point) && (220 == device.Request().water));

		// Pump off: the water temperature is not valid.
		frame.data = { 0x04, 0x1A, 0x26, 0xFF };
		device.OnFrame(frame, {}, 0);
		CHECK(!device.Request().water_valid && !device.Request().heat_wanted);
	}

	void OtherAddressesGetNoReply()
	{
		JxiDevice device;
		for (int address = 0; address < 256; ++address)
		{
			if (JxiDevice::ADDRESS != address)
			{
				CHECK(!device.OnFrame({ static_cast<uint8_t>(address), 0x0C, { 0x1E, 0x1A, 0x26, 0x16 }, 4 }, {}, 0));
				CHECK(!device.OnFrame({ static_cast<uint8_t>(address), 0x00, {}, 0 }, {}, 0));
			}
		}
		CHECK(!device.OnFrame({ 0x68, 0x0C, { 0x1E }, 1 }, {}, 0));
		CHECK(!device.OnFrame({ 0x68, 0x53, {}, 0 }, {}, 0));
	}

	void DamagedFramesAreDropped()
	{
		JandyFrameDecoder decoder;
		CHECK(Decode(decoder, { 0x10, 0x02, 0x68, 0x0C, 0x19, 0x55, 0x66, 0x4E, 0xA9, 0x10, 0x03 }).empty());
		CHECK(1 == decoder.DamagedFrames());

		// A frame that starts in the middle of another one: the second is read.
		CHECK(1 == Decode(decoder, { 0x10, 0x02, 0x68, 0x0C, 0x10, 0x02, 0x68, 0x00, 0x7A, 0x10, 0x03 }).size());
		CHECK(2 == decoder.DamagedFrames());

		// A long message for another device is skipped and is not an error.
		std::vector<uint8_t> text{ 0x10, 0x02, 0x40, 0x04 };
		text.resize(60, 0x20);
		text.insert(text.end(), { 0x00, 0x10, 0x03 });
		CHECK(Decode(decoder, text).empty());
		CHECK(2 == decoder.DamagedFrames());
	}

	void EveryValueSurvivesTheEscape()
	{
		for (int value = 0; value < 256; ++value)
		{
			const std::array<uint8_t, 4> content{ 0x0C, static_cast<uint8_t>(value), 0x10, 0x10 };
			JandyFrameDecoder decoder;
			const auto frames = Decode(decoder, Bytes(EncodeFrame(0x68, content)));
			CHECK((1 == frames.size()) && (value == frames[0].data[0]) && (3 == frames[0].data_size) && (0x10 == frames[0].data[2]));
		}
	}

	void ListenOnlyNeverAnswersAndFindsAnotherHeater()
	{
		BusListener listener;
		const auto feed = [&listener](const WireBytes& wire, bool may_answer)
		{
			int replies = 0;
			for (const auto byte : wire.View())
			{
				replies += listener.OnByte(byte, {}, may_answer, 0).has_value() ? 1 : 0;
			}
			return replies;
		};

		const std::array<uint8_t, 5> request{ 0x0C, 0x1E, 26, 38, 22 };
		const std::array<uint8_t, 4> status{ 0x0D, 0x00, 0x00, 0x00 };
		CHECK(0 == feed(EncodeFrame(0x68, request), false));
		CHECK((1 == listener.Health().heater_polls) && (0 == listener.Health().other_answers));
		feed(EncodeFrame(0x00, status), false);
		CHECK(1 == listener.Health().other_answers);

		// An answer to a poll of another device is not a second heater.
		feed(EncodeFrame(0x40, request), false);
		feed(EncodeFrame(0x00, status), false);
		CHECK(1 == listener.Health().other_answers);

		CHECK(1 == feed(EncodeFrame(0x68, request), true));
	}

	void HeatPumpAloneBelowBothRules()
	{
		Rig rig;
		rig.Spa(330, 380);
		rig.Run(20 * MINUTE);
		CHECK(rig.Out().heat_pump_contact && rig.heat_pump.IsRunning());
		CHECK(!rig.Out().gas_demand && !rig.Burns());
		CHECK(rig.Out().report.heating);
	}

	void GasJoinsAtTheSetPoint()
	{
		Rig rig;
		rig.Spa(360, 390);
		rig.Run(10 * MINUTE);
		CHECK(rig.Out().heat_pump_contact && rig.Burns());
		CHECK(GasReason::SetPoint == rig.Out().gas_reason);

		// 102 degrees F is 38.9 degrees C and counts as 39.
		rig.request.spa_set_point = CelsiusTenths(102, false);
		rig.Run(SECOND);
		CHECK(GasReason::SetPoint == rig.Out().gas_reason);
	}

	void GasJoinsForAColdSpaAndStopsAtTheSetPoint()
	{
		Rig rig;
		rig.Run(10 * MINUTE);	// The panel is there, nothing is on.
		rig.Spa(270, 380);
		rig.Run(2 * MINUTE);
		CHECK(!rig.Out().gas_demand);	// The water in the pipe must pass first.
		rig.Run(3 * MINUTE);
		CHECK(rig.Burns() && (GasReason::ColdSpa == rig.Out().gas_reason));

		// It goes on when the gap is small again, and stops at the set point.
		rig.request.water = 370;
		rig.Run(MINUTE);
		CHECK(rig.Burns());
		rig.request.water = 380;
		rig.request.heat_wanted = false;
		rig.Run(SECOND);
		CHECK(!rig.Out().gas_demand && !rig.Out().heat_pump_contact);

		// A small reheat is for the heat pump alone.
		rig.request.water = 370;
		rig.request.heat_wanted = true;
		rig.Run(10 * MINUTE);
		CHECK(rig.Out().heat_pump_contact && !rig.Out().gas_demand);
	}

	void PoolHeatNeverUsesGas()
	{
		Rig rig;
		rig.controller.Settings({ SpaHeater::GasOnly, true, 30, 2, 120, 40 });
		rig.request = { true, false, true, true, 300, 400, 200 };
		rig.Run(30 * MINUTE);
		CHECK(rig.Out().heat_pump_contact && !rig.Out().gas_demand && (0 == rig.gas.Ignitions()));
	}

	void GasNeverGetsMoreThanFortyDegrees()
	{
		Rig rig;
		rig.Spa(380, 410);
		rig.Run(10 * MINUTE);
		CHECK(rig.Burns() && (400 == rig.Out().gas_set_point));
		rig.request.water = 400;
		rig.Run(SECOND);
		CHECK(!rig.Out().gas_demand);
	}

	void BothStopTogetherAndShareTheWait()
	{
		Rig rig;
		rig.Spa(360, 400);
		rig.Run(10 * MINUTE);
		CHECK(rig.Burns() && rig.heat_pump.IsRunning());

		rig.request.heat_wanted = false;
		rig.Run(SECOND);
		CHECK(!rig.Out().heat_pump_contact && !rig.Out().gas_demand);
		rig.Run(SECOND);
		CHECK(!rig.Burns() && !rig.heat_pump.IsRunning() && !rig.Out().report.heating);

		rig.request.heat_wanted = true;
		rig.Run(4 * MINUTE);
		CHECK(!rig.Out().heat_pump_contact && !rig.Out().gas_demand && (0 < rig.Out().restart_wait_s));
		rig.Run(2 * MINUTE);
		CHECK(rig.Out().heat_pump_contact && rig.Out().gas_demand);
	}

	void SilentPanelStopsEverything()
	{
		Rig rig;
		rig.Spa(360, 400);
		rig.Run(10 * MINUTE);
		rig.panel_alive = false;
		rig.Run(SECOND);
		CHECK(!rig.Out().heat_pump_contact && !rig.Out().gas_demand && !rig.Out().gas_cut_off_closed);

		JxiDevice device;
		CHECK(!device.PanelIsAlive(0));
		device.OnFrame({ 0x68, 0x00, {}, 0 }, {}, 1'000);
		CHECK(device.PanelIsAlive(1'000 + JxiDevice::PANEL_TIMEOUT_MS - 1));
		CHECK(!device.PanelIsAlive(1'000 + JxiDevice::PANEL_TIMEOUT_MS));
	}

	void GasLockoutLeavesTheHeatPumpOn()
	{
		Rig rig;
		rig.gas.InjectFault(MockGasHeater::Fault::NoIgnition);
		rig.Spa(360, 400);
		rig.Run(12 * MINUTE);
		CHECK(MockGasHeater::State::Lockout == rig.gas.CurrentState());
		CHECK(rig.heat_pump.IsRunning() && !rig.Out().gas_demand && !rig.Out().gas_cut_off_closed);
		CHECK(rig.Out().report.heating && (JxiFault::FIELD_INTERLOCK == rig.Out().report.faults));
		CHECK(0 != (rig.Out().alerts & Alert::GAS_LOCKED_OUT));

		// Only a person brings gas back: first at the heater, then here.
		rig.gas.InjectFault(MockGasHeater::Fault::None);
		rig.Run(10 * MINUTE);
		CHECK(!rig.Out().gas_demand && (JxiFault::FIELD_INTERLOCK == rig.Out().report.faults));
		rig.controller.ResetGas();
		rig.Run(2 * MINUTE);
		CHECK(rig.Burns());
	}

	void SilentGasHeaterIsCutOff()
	{
		Rig rig;
		rig.Spa(360, 400);
		rig.Run(10 * MINUTE);
		rig.gas.InjectFault(MockGasHeater::Fault::NoData);
		rig.Run(MINUTE);
		CHECK(rig.Out().gas_cut_off_closed);
		rig.Run(MINUTE);
		CHECK(!rig.Out().gas_cut_off_closed && (0 != (rig.Out().alerts & Alert::GAS_SILENT)));
		rig.Run(SECOND);
		CHECK((0.0F == rig.gas.HeatW()) && rig.heat_pump.IsRunning());
	}

	void GasTakesOverFromAFaultyHeatPump()
	{
		for (const auto fault : { MockHeatPump::Fault::LowRefrigerant, MockHeatPump::Fault::DoesNotStart })
		{
			Rig rig;
			rig.heat_pump.InjectFault(fault);
			rig.Spa(350, 380);
			rig.Run(15 * MINUTE);
			CHECK(rig.Burns() && (GasReason::HeatPumpFailed == rig.Out().gas_reason));
			CHECK(0 != (rig.Out().alerts & Alert::TAKEOVER));
			CHECK(0 == (rig.Out().alerts & Alert::NO_HEAT));
		}

		Rig rig;
		rig.controller.Settings({ SpaHeater::Automatic, false, 39, 8, 120, 40 });
		rig.heat_pump.InjectFault(MockHeatPump::Fault::LowRefrigerant);
		rig.Spa(350, 380);
		rig.Run(15 * MINUTE);
		CHECK(!rig.Out().gas_demand && (0 != (rig.Out().alerts & Alert::NO_HEAT)));
	}

	void GasHelpsWhenTheHeatPumpIsTooSlow()
	{
		// Seven degrees are missing. The water rises one degree in each period.
		const auto warm_up = [](int longest_minutes, uint64_t minutes_for_a_degree)
		{
			Rig rig;
			auto settings = rig.controller.Settings();
			settings.longest_warm_up_minutes = longest_minutes;
			rig.controller.Settings(settings);
			rig.Spa(230, 300);
			rig.Run(10 * MINUTE);
			for (int degree = 0; (degree < 3) && (GasReason::NotNeeded == rig.Out().gas_reason); ++degree)
			{
				rig.request.water += 10;
				rig.Run(minutes_for_a_degree * MINUTE);
			}
			return rig;
		};

		CHECK(GasReason::NotNeeded == warm_up(0, 20).Out().gas_reason);
		CHECK(GasReason::NotNeeded == warm_up(60, 7).Out().gas_reason);

		auto slow = warm_up(60, 20);
		CHECK(GasReason::SlowHeatPump == slow.Out().gas_reason);
		slow.Run(10 * MINUTE);
		CHECK(slow.Burns() && slow.Out().heat_pump_contact);

		// It stays until the set point is reached. The choice against gas wins.
		slow.request.water = 290;
		slow.Run(MINUTE);
		CHECK(slow.Burns());
		slow.controller.Choose(SessionChoice::NoGas);
		slow.Run(MINUTE);
		CHECK(!slow.Out().gas_demand);
	}

	void APanelSeesAHeaterThatIsSilentOrDoesNotStart()
	{
		for (const auto fault : { MockHeatPump::Fault::DoesNotStart, MockHeatPump::Fault::NoData })
		{
			Rig rig;
			rig.controller.Settings({ SpaHeater::HeatPumpOnly, false, 39, 8, 120, 30 });
			rig.heat_pump.InjectFault(fault);
			rig.Spa(260, 300);
			rig.Run(MINUTE);
			CHECK(0 == rig.Out().report.faults);
			rig.Run(11 * MINUTE);
			CHECK((0 != (rig.Out().alerts & Alert::NO_HEAT)) && (JxiFault::FIELD_INTERLOCK == rig.Out().report.faults));
		}

		Rig rig;
		rig.gas.InjectFault(MockGasHeater::Fault::NoData);
		rig.Run(2 * MINUTE);
		CHECK((Alert::GAS_SILENT == rig.Out().alerts) && (JxiFault::FIELD_INTERLOCK == rig.Out().report.faults));
		rig.gas.InjectFault(MockGasHeater::Fault::None);
		rig.controller.ResetGas();
		rig.Run(MINUTE);
		CHECK(0 == rig.Out().report.faults);
	}

	void ANormalStopOfTheHeatPumpIsNoFault()
	{
		// The panel does not know the water temperature, so only the heat pump knows that it is ready.
		Rig rig;
		rig.controller.Settings({ SpaHeater::HeatPumpOnly, false, 39, 8, 120, 30 });
		rig.Spa(260, 380);
		rig.request.water_valid = false;
		rig.Run(12 * MINUTE);
		CHECK(rig.heat_pump.IsRunning());

		rig.heat_pump.OwnSetPoint(20.0F);
		for (int second = 0; second < 1200; ++second)
		{
			rig.Run(SECOND);
			CHECK((0 == rig.Out().report.faults) && (0 == (rig.Out().alerts & Alert::HEAT_PUMP_NOT_RUNNING)));
		}
		CHECK(0 != (rig.Out().alerts & Alert::HEAT_PUMP_LIMIT));

		// A heat pump that stops for another reason has 5 minutes to start again.
		rig.heat_pump.OwnSetPoint(41.0F);
		rig.Run(12 * MINUTE);
		CHECK(rig.heat_pump.IsRunning());
		rig.heat_pump.InjectFault(MockHeatPump::Fault::DoesNotStart);
		rig.Run(4 * MINUTE);
		CHECK(0 == rig.Out().report.faults);
		rig.Run(2 * MINUTE);
		CHECK(JxiFault::FIELD_INTERLOCK == rig.Out().report.faults);
	}

	void AHeatPumpThatRunsAgainIsNoFault()
	{
		Rig rig;
		rig.heat_pump.InjectFault(MockHeatPump::Fault::LowRefrigerant);
		rig.Spa(260, 310);
		rig.Run(15 * MINUTE);
		CHECK(rig.Burns());

		rig.heat_pump.InjectFault(MockHeatPump::Fault::None);
		rig.gas.InjectFault(MockGasHeater::Fault::HighLimit);
		rig.Run(3 * MINUTE);
		CHECK(rig.heat_pump.IsRunning() && (Alert::GAS_LOCKED_OUT == rig.Out().alerts));

		// Gas may help again, and then the heat pump continues alone.
		rig.gas.InjectFault(MockGasHeater::Fault::None);
		rig.controller.ResetGas();
		rig.Run(20 * MINUTE);
		CHECK(rig.heat_pump.IsRunning() && !rig.Out().gas_demand && (0 == rig.Out().alerts));
	}

	void AProbeAfterAPauseDoesNotRenewTheOldRequest()
	{
		JandyFrameDecoder decoder;
		JxiDevice device;
		HeatController controller(0);
		const std::array<uint8_t, 5> wants_heat{ 0x0C, 0x1E, 26, 38, 22 };
		const std::array<uint8_t, 1> probe{ 0x00 };
		const auto receive = [&](std::span<const uint8_t> payload, uint64_t now_ms)
		{
			for (const auto& frame : Decode(decoder, Bytes(EncodeFrame(0x68, payload))))
			{
				device.OnFrame(frame, {}, now_ms);
			}
			return controller.Update({ now_ms, device.PanelIsAlive(now_ms), device.Request(), { .responding = true }, { .responding = true } });
		};

		uint64_t now_ms = 0;
		for (; now_ms < (6 * MINUTE); now_ms += SECOND)
		{
			receive(wants_heat, now_ms);
		}
		CHECK(controller.Outputs().heat_pump_contact && controller.Outputs().gas_demand);

		// A probe between two requests changes nothing.
		CHECK(receive(probe, now_ms).heat_pump_contact);

		// The pause is longer than the restart wait, so that wait does not hide an old request.
		controller.Update({ now_ms + (11 * SECOND), false, device.Request(), { .responding = true }, { .responding = true } });
		now_ms += 7 * MINUTE;
		const auto after = receive(probe, now_ms);
		CHECK(device.PanelIsAlive(now_ms) && !after.heat_pump_contact && !after.gas_demand);
		CHECK(receive(wants_heat, now_ms + SECOND).heat_pump_contact);
	}

	void AnOldRequestDoesNotHeatAfterAPause()
	{
		// The panel takes its own relay back when nobody answers, so both could heat at once.
		StoredSettings settings;
		settings.may_answer = true;
		BridgeApp app(settings);
		LinkSnapshot link;
		link.panel_alive = true;
		link.has_answered = true;
		link.request = { false, true, true, true, 300, 380, 250 };
		uint64_t now_ms = 0;
		const auto run = [&](uint64_t duration_ms, bool is_answering)
		{
			for (const auto end = now_ms + duration_ms; now_ms < end; now_ms += 100)
			{
				link.last_answer_ms = is_answering ? now_ms : link.last_answer_ms;
				app.Update(now_ms, link);
			}
		};

		run(6 * MINUTE, true);
		CHECK(app.Outputs().heat_pump_contact);
		app.Command("answer 0");
		run(6 * MINUTE, false);
		CHECK(!app.Outputs().heat_pump_contact && !app.Outputs().gas_cut_off_closed);
		app.Command("answer 1");
		run(5 * SECOND, false);
		CHECK(!app.Outputs().heat_pump_contact && !app.Outputs().gas_cut_off_closed);
		run(SECOND, true);
		CHECK(app.Outputs().heat_pump_contact);
	}

	void GasHeatsAloneAboveTheLimitOfTheHeatPump()
	{
		Rig rig;
		rig.controller.Settings({});
		rig.heat_pump.OwnSetPoint(32.0F);
		rig.Spa(290, 340);	// Neither gas rule applies.
		rig.Run(10 * MINUTE);
		CHECK(rig.heat_pump.IsRunning() && !rig.Out().gas_demand);

		rig.request.water = 300;
		rig.Run(15 * MINUTE);
		CHECK(!rig.Out().heat_pump_contact && rig.Burns() && (GasReason::HeatPumpLimit == rig.Out().gas_reason));
		CHECK(Alert::HEAT_PUMP_LIMIT == rig.Out().alerts);	// It is no fault and no takeover.
		CHECK((0 == rig.Out().report.faults) && rig.Out().report.heating);

		// Without gas, nothing can heat warmer water. The heat pump comes back below its limit.
		rig.controller.Choose(SessionChoice::NoGas);
		rig.Run(MINUTE);
		CHECK(!rig.Out().gas_demand && (0 != (rig.Out().alerts & Alert::NO_HEAT)));
		rig.request.water = 290;
		rig.Run(10 * MINUTE);
		CHECK(rig.heat_pump.IsRunning() && !rig.Out().gas_demand && (0 == rig.Out().alerts));
	}

	void HeatPumpTakesOverFromFaultyGas()
	{
		Rig rig;
		rig.controller.Settings({ SpaHeater::GasOnly, true, 39, 8, 120, 30 });
		rig.Spa(250, 380);
		rig.Run(10 * MINUTE);
		CHECK(rig.Burns() && !rig.Out().heat_pump_contact);

		rig.gas.InjectFault(MockGasHeater::Fault::HighLimit);
		rig.Run(5 * MINUTE);
		CHECK(rig.heat_pump.IsRunning() && !rig.Out().gas_demand);
		CHECK(0 != (rig.Out().alerts & Alert::TAKEOVER));
		CHECK(0 != (rig.Out().report.faults & JxiFault::HIGH_LIMIT));
	}

	void SessionChoicesEndWithTheSpa()
	{
		Rig rig;
		rig.Spa(350, 380);
		rig.Run(6 * MINUTE);
		CHECK(!rig.Out().gas_demand);
		rig.controller.Choose(SessionChoice::HeatFaster);
		rig.Run(MINUTE);
		CHECK(rig.Burns() && (GasReason::HeatFaster == rig.Out().gas_reason));

		rig.request.spa_active = false;
		rig.request.heat_wanted = false;
		rig.Run(SECOND);
		CHECK(SessionChoice::None == rig.controller.Choice());

		Rig quiet;
		quiet.controller.Choose(SessionChoice::NoGas);
		quiet.Spa(270, 400);
		quiet.Run(20 * MINUTE);
		CHECK(quiet.heat_pump.IsRunning() && !quiet.Out().gas_demand);
	}

	void BoostHasALimit()
	{
		Rig rig;
		rig.controller.Settings({ SpaHeater::Automatic, true, 39, 8, 30, 40 });
		rig.Spa(360, 400);
		rig.Run(40 * MINUTE);
		CHECK(!rig.Out().gas_demand && rig.Out().heat_pump_contact);
		CHECK(0 != (rig.Out().alerts & Alert::BOOST_TOO_LONG));
	}

	void TheHeatersKeepTheirOwnProtection()
	{
		Rig rig;
		rig.Spa(360, 400);
		rig.Run(10 * MINUTE);
		rig.water_flows = false;
		rig.Run(2 * SECOND);
		CHECK((0.0F == rig.gas.HeatW()) && !rig.heat_pump.IsRunning());
	}

	void WholeSessionWithTheBenchPanel()
	{
		// The same path as on the board: panel bytes in, reply bytes out, heat into the water.
		StoredSettings settings;
		settings.may_answer = true;
		settings.spa_litres = 1'500;
		BridgeApp app(settings);
		BusListener listener;
		uint64_t now_ms = 0;

		const auto run = [&](uint64_t duration_ms)
		{
			for (const auto end = now_ms + duration_ms; now_ms < end; now_ms += 500)
			{
				LinkSnapshot link;
				const auto request = EncodeFrame(0x68, app.Bench().Request());
				for (const auto byte : request.View())
				{
					if (const auto reply = listener.OnByte(byte, app.Outputs().report, true, now_ms))
					{
						JandyFrameDecoder decoder;
						for (const auto& frame : Decode(decoder, Bytes(*reply)))
						{
							app.Bench().OnReply(frame, now_ms);
						}
					}
				}
				link.panel_alive = listener.Device().PanelIsAlive(now_ms);
				link.has_answered = true;
				link.last_answer_ms = now_ms;
				link.request = listener.Device().Request();
				app.Update(now_ms, link);
			}
		};

		run(6 * MINUTE);
		CHECK(std::string_view("the spa is not on") == app.Command("session faster"));
		CHECK(std::string_view("ok") == app.Command("bench_spa_heat 1"));
		CHECK(std::string_view("ok") == app.Command("bench_spa 1"));
		run(10 * MINUTE);
		CHECK(app.Outputs().gas_demand && app.Bench().SeesHeating());

		run(90 * MINUTE);
		CHECK((380 <= listener.Device().Request().water) && (390 > listener.Device().Request().water));
		CHECK(!app.Outputs().gas_demand);

		// Spa off while it heats: the panel cools down, and both heaters are off.
		app.Command("bench_set_point 40");
		run(8 * MINUTE);
		CHECK(app.Bench().SeesHeating());
		app.Command("bench_spa 0");
		run(MINUTE);
		CHECK(app.Bench().IsCoolingDown() && !app.Outputs().heat_pump_contact && !app.Outputs().gas_demand);
		run(5 * MINUTE);
		CHECK(!app.Bench().IsCoolingDown());

		std::array<char, 6'000> buffer{};
		CHECK(0 < app.WriteState(buffer));
		CHECK(0 < app.WriteHistory(buffer));
		std::array<char, 100> small{};
		CHECK(0 == app.WriteState(small));
	}

	void CommandsAreChecked()
	{
		BridgeApp app({});
		const auto is_ok = [&app](const char* text) { return std::string_view("ok") == app.Command(text); };

		CHECK(!app.Settings().may_answer);	// A new board only listens.
		CHECK(is_ok("gas_from 40") && (40 == app.Settings().boost.gas_from_set_point) && app.TakeSettingsChanged());
		CHECK(is_ok("gas_from 0") && is_ok("gas_colder 15") && is_ok("spa_heater gas"));
		for (const char* bad : { "gas_from 41", "gas_from 29", "gas_from", "gas_from x", "gas_from 39x", "gas_colder 1", "longest_boost 0", "takeover 2", "spa_heater oil", "speed 0", "", " ", "nothing 1" })
		{
			CHECK(!is_ok(bad));
		}
		CHECK(0 == app.Settings().boost.gas_from_set_point);

		LinkSnapshot link;
		link.health.other_answers = 1;
		app.Update(100, link);
		CHECK(!is_ok("answer 1"));
		app.Update(200, {});
		CHECK(is_ok("answer 1"));

		StoredSettings damaged;
		damaged.boost.gas_from_set_point = 99;
		damaged.may_answer = true;
		CHECK(!BridgeApp(damaged).Settings().may_answer);
	}

	void PacketsSurviveNoise()
	{
		const std::vector<uint8_t> payload{ 0xA5, 0x5A, 0x10, 0x02 };
		const auto header = PacketHeader(Channel::Bus, payload.size());
		std::vector<uint8_t> wire{ 'b', 'o', 'o', 't', 0xA5, 'x', 0xA5 };
		wire.insert(wire.end(), header.begin(), header.end());
		wire.insert(wire.end(), payload.begin(), payload.end());
		wire.push_back(PacketChecksum(Channel::Bus, payload));

		PacketReader reader;
		int packets = 0;
		for (const auto byte : wire)
		{
			packets += reader.Push(byte) ? 1 : 0;
		}
		CHECK(1 == packets);
		CHECK(std::vector<uint8_t>(reader.Payload().begin(), reader.Payload().end()) == payload);
	}
}

int main()
{
	const std::vector<std::pair<const char*, std::function<void()>>> tests
	{
		{ "RepliesMatchTheRecordedMessages", RepliesMatchTheRecordedMessages },
		{ "CelsiusRequestIsRead", CelsiusRequestIsRead },
		{ "OtherAddressesGetNoReply", OtherAddressesGetNoReply },
		{ "DamagedFramesAreDropped", DamagedFramesAreDropped },
		{ "EveryValueSurvivesTheEscape", EveryValueSurvivesTheEscape },
		{ "ListenOnlyNeverAnswersAndFindsAnotherHeater", ListenOnlyNeverAnswersAndFindsAnotherHeater },
		{ "HeatPumpAloneBelowBothRules", HeatPumpAloneBelowBothRules },
		{ "GasJoinsAtTheSetPoint", GasJoinsAtTheSetPoint },
		{ "GasJoinsForAColdSpaAndStopsAtTheSetPoint", GasJoinsForAColdSpaAndStopsAtTheSetPoint },
		{ "PoolHeatNeverUsesGas", PoolHeatNeverUsesGas },
		{ "GasNeverGetsMoreThanFortyDegrees", GasNeverGetsMoreThanFortyDegrees },
		{ "BothStopTogetherAndShareTheWait", BothStopTogetherAndShareTheWait },
		{ "SilentPanelStopsEverything", SilentPanelStopsEverything },
		{ "GasLockoutLeavesTheHeatPumpOn", GasLockoutLeavesTheHeatPumpOn },
		{ "SilentGasHeaterIsCutOff", SilentGasHeaterIsCutOff },
		{ "GasTakesOverFromAFaultyHeatPump", GasTakesOverFromAFaultyHeatPump },
		{ "GasHelpsWhenTheHeatPumpIsTooSlow", GasHelpsWhenTheHeatPumpIsTooSlow },
		{ "APanelSeesAHeaterThatIsSilentOrDoesNotStart", APanelSeesAHeaterThatIsSilentOrDoesNotStart },
		{ "ANormalStopOfTheHeatPumpIsNoFault", ANormalStopOfTheHeatPumpIsNoFault },
		{ "AHeatPumpThatRunsAgainIsNoFault", AHeatPumpThatRunsAgainIsNoFault },
		{ "AProbeAfterAPauseDoesNotRenewTheOldRequest", AProbeAfterAPauseDoesNotRenewTheOldRequest },
		{ "AnOldRequestDoesNotHeatAfterAPause", AnOldRequestDoesNotHeatAfterAPause },
		{ "GasHeatsAloneAboveTheLimitOfTheHeatPump", GasHeatsAloneAboveTheLimitOfTheHeatPump },
		{ "HeatPumpTakesOverFromFaultyGas", HeatPumpTakesOverFromFaultyGas },
		{ "SessionChoicesEndWithTheSpa", SessionChoicesEndWithTheSpa },
		{ "BoostHasALimit", BoostHasALimit },
		{ "TheHeatersKeepTheirOwnProtection", TheHeatersKeepTheirOwnProtection },
		{ "WholeSessionWithTheBenchPanel", WholeSessionWithTheBenchPanel },
		{ "CommandsAreChecked", CommandsAreChecked },
		{ "PacketsSurviveNoise", PacketsSurviveNoise },
	};

	for (const auto& [name, test] : tests)
	{
		const int before = failures;
		test();
		std::printf("%s %s\n", (before == failures) ? "ok    " : "FAILED", name);
	}

	std::printf("%zu tests, %d failed checks\n", tests.size(), failures);
	return (0 == failures) ? 0 : 1;
}
