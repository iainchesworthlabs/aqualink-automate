#include "control_task.h"

#include <algorithm>
#include <array>
#include <optional>

#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "cores.h"
#include "shared_state.h"
#include "trace.h"
#include "triple_buffer.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr TickType_t CONTROL_INTERVAL{ pdMS_TO_TICKS(100) };
		constexpr TickType_t ANSWER_LIMIT{ pdMS_TO_TICKS(1'000) };
		constexpr UBaseType_t QUEUE_SIZE{ 4 };

		struct Request
		{
			uint32_t number{ 0 };			// Zero: a reply for the bench panel, which needs no answer.
			std::size_t size{ 0 };
			std::array<char, 160> text{};
			JandyFrame frame{};
		};

		struct Answer
		{
			uint32_t number{ 0 };
			const char* text{ "" };
		};

		QueueHandle_t requests{ nullptr };
		QueueHandle_t answers{ nullptr };
		QueueHandle_t to_save{ nullptr };
		SemaphoreHandle_t ask_lock{ nullptr };
		SemaphoreHandle_t read_lock{ nullptr };
		std::optional<BridgeApp> control_app;					// Only the control task uses it.
		std::optional<TripleBuffer<BridgeApp>> copies;

		void RunControl(void*)
		{
			auto& shared = SharedState::Instance();
			auto& app = *control_app;
			static Request request;
			ESP_ERROR_CHECK(esp_task_wdt_add(nullptr));

			auto wake = xTaskGetTickCount();
			while (true)
			{
				vTaskDelayUntil(&wake, CONTROL_INTERVAL);
				esp_task_wdt_reset();
				Trace::ScopedZone zone(Trace::Zone::Control, Trace::Track::Control);

				// A limited number, so that a flood of requests cannot delay the rules.
				Answer answer;
				for (UBaseType_t i = 0; (i < QUEUE_SIZE) && (0 == answer.number) && (pdTRUE == xQueueReceive(requests, &request, 0)); ++i)
				{
					if (0 == request.number)
					{
						app.Bench().OnReply(request.frame, app.AppMs());
					}
					else
					{
						answer = { request.number, app.Command({ request.text.data(), request.size }) };
					}
				}

				const auto guard = shared.Guard();
				app.HeatPumpContact(guard.heat_pump_is_closed);
				app.Update(NowMs(), shared.Link(), guard.outputs.stop);

				const auto& outputs = app.Outputs();
				shared.Wish({ NowMs(), outputs.heat_pump_contact, outputs.gas_demand, outputs.gas_cut_off_closed, PanelSource::AquaLink == app.Source() });
				shared.PublishReport(outputs.report, app.MayAnswer(), app.Source());

				if (app.TakeLinkReset())
				{
					shared.LinkResetWanted = true;
					++shared.LinkResets;
				}
				if (app.TakeSafetyReset())
				{
					shared.SafetyResetWanted = true;
				}
				if (app.TakeSettingsChanged())
				{
					Trace::Enable(app.Settings().profiling);
					xQueueOverwrite(to_save, &app.Settings());
				}

				copies->Write(app);
				if (0 != answer.number)
				{
					xQueueOverwrite(answers, &answer);
				}
			}
		}
	}

	void StartControl(const StoredSettings& settings)
	{
		requests = xQueueCreate(QUEUE_SIZE, sizeof(Request));
		answers = xQueueCreate(1, sizeof(Answer));
		to_save = xQueueCreate(1, sizeof(StoredSettings));
		ask_lock = xSemaphoreCreateMutex();
		read_lock = xSemaphoreCreateMutex();
		control_app.emplace(settings);
		copies.emplace(*control_app);
		xTaskCreatePinnedToCore(RunControl, "control", 6'144, nullptr, CONTROL_PRIORITY, nullptr, SAFETY_CORE);
	}

	AppCopy::AppCopy()
	{
		xSemaphoreTake(read_lock, portMAX_DELAY);
	}

	AppCopy::~AppCopy()
	{
		xSemaphoreGive(read_lock);
	}

	const BridgeApp* AppCopy::operator->() const
	{
		return &copies->Read();
	}

	const char* AskControl(std::string_view command)
	{
		static uint32_t last_number{ 0 };
		static Request request;

		if (command.size() > request.text.size())
		{
			return "too long";
		}

		const char* result = "the heating rules do not answer";
		xSemaphoreTake(ask_lock, portMAX_DELAY);
		last_number = std::max<uint32_t>(1, last_number + 1);
		request.number = last_number;
		request.size = command.size();
		std::copy(command.begin(), command.end(), request.text.begin());

		if (pdTRUE == xQueueSend(requests, &request, ANSWER_LIMIT))
		{
			// An answer that came too late for the command before this one is skipped.
			Answer answer;
			while (pdTRUE == xQueueReceive(answers, &answer, ANSWER_LIMIT))
			{
				if (last_number == answer.number)
				{
					result = answer.text;
					break;
				}
			}
		}
		xSemaphoreGive(ask_lock);
		return result;
	}

	void GiveBenchReply(const JandyFrame& frame)
	{
		static Request request;		// Only the bench task comes here.
		request.frame = frame;
		xQueueSend(requests, &request, 0);
	}

	bool WaitForSettings(StoredSettings& settings)
	{
		return pdTRUE == xQueueReceive(to_save, &settings, pdMS_TO_TICKS(1'000));
	}

}
// namespace HeaterBridge
