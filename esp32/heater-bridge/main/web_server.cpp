#include "web_server.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"

#include "control_task.h"
#include "cores.h"
#include "management.h"
#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"

extern const char PAGE_START[] asm("_binary_index_html_start");
extern const char PAGE_END[] asm("_binary_index_html_end");
extern const char FONT_START[] asm("_binary_hanken_3_woff2_start");
extern const char FONT_END[] asm("_binary_hanken_3_woff2_end");

namespace HeaterBridge
{

	namespace
	{
		constexpr std::size_t FIRST_PART_SIZE{ sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t) };
		constexpr int PIN_TRIES{ 5 };
		constexpr uint64_t PIN_LOCK_MS{ 60'000 };

		// The server handles one request at a time, so one buffer is enough.
		std::array<char, 8'192> buffer{};

		esp_err_t SendJson(httpd_req_t* request, std::size_t size)
		{
			if (0 == size)
			{
				return httpd_resp_send_500(request);
			}
			httpd_resp_set_type(request, "application/json");
			httpd_resp_set_hdr(request, "Cache-Control", "no-store");
			return httpd_resp_send(request, buffer.data(), static_cast<ssize_t>(size));
		}

		esp_err_t GetPage(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			httpd_resp_set_type(request, "text/html; charset=utf-8");
			httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
			httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
			return httpd_resp_send(request, PAGE_START, PAGE_END - PAGE_START - 1);
		}

		esp_err_t GetFont(httpd_req_t* request)
		{
			httpd_resp_set_type(request, "font/woff2");
			httpd_resp_set_hdr(request, "Cache-Control", "max-age=604800");
			return httpd_resp_send(request, FONT_START, FONT_END - FONT_START);
		}

		esp_err_t GetState(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			return SendJson(request, WriteFullState(buffer));
		}

		esp_err_t GetHistory(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			return SendJson(request, AppCopy()->WriteHistory(buffer));
		}

		esp_err_t GetMessages(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			std::array<char, 40> query{};
			std::array<char, 12> after{};
			if (ESP_OK == httpd_req_get_url_query_str(request, query.data(), query.size()))
			{
				httpd_query_key_value(query.data(), "after", after.data(), after.size());
			}
			return SendJson(request, SharedState::Instance().Messages.Write(static_cast<uint32_t>(std::strtoul(after.data(), nullptr, 10)), NowMs(), buffer));
		}

		esp_err_t GetSettings(httpd_req_t* request)
		{
			const auto size = AppCopy()->WriteSettings(buffer);
			httpd_resp_set_type(request, "text/plain");
			httpd_resp_set_hdr(request, "Cache-Control", "no-store");
			return httpd_resp_send(request, buffer.data(), static_cast<ssize_t>(size));
		}

		esp_err_t GetTrace(httpd_req_t* request)
		{
			httpd_resp_set_type(request, "application/json");
			httpd_resp_set_hdr(request, "Content-Disposition", "attachment; filename=\"heater-bridge-trace.json\"");

			Trace::Exporter exporter;
			while (const auto size = exporter.Next(buffer))
			{
				if (ESP_OK != httpd_resp_send_chunk(request, buffer.data(), static_cast<ssize_t>(size)))
				{
					return ESP_FAIL;
				}
			}
			return httpd_resp_send_chunk(request, nullptr, 0);
		}

		// Everybody on the network may look. Only somebody with the PIN on the label may change things.
		// The own header also stops a page of another site from sending a command.
		const char* CheckPin(httpd_req_t* request)
		{
			static int wrong_tries{ 0 };
			static uint64_t locked_until_ms{ 0 };

			if (NowMs() < locked_until_ms)
			{
				return "too many wrong PINs, wait one minute";
			}

			std::array<char, 16> given{};
			if (ESP_OK != httpd_req_get_hdr_value_str(request, "X-Pin", given.data(), given.size()))
			{
				return "the PIN is missing";
			}

			if (0 != std::strcmp(given.data(), SettingsStore::Pin().data()))
			{
				if (PIN_TRIES <= ++wrong_tries)
				{
					wrong_tries = 0;
					locked_until_ms = NowMs() + PIN_LOCK_MS;
				}
				return "the PIN is wrong";
			}

			wrong_tries = 0;
			return nullptr;
		}

		// A wait of the network is no error, but a connection that stays silent is.
		int Receive(httpd_req_t* request, std::span<char> target)
		{
			constexpr int TRIES{ 6 };	// Of 5 seconds each.
			int count = HTTPD_SOCK_ERR_TIMEOUT;
			for (int i = 0; (i < TRIES) && (HTTPD_SOCK_ERR_TIMEOUT == count); ++i)
			{
				count = httpd_req_recv(request, target.data(), target.size());
			}
			return count;
		}

		esp_err_t Refuse(httpd_req_t* request, const char* status, const char* reason)
		{
			// A browser shows the reason only if the board reads the whole file first.
			while (0 < Receive(request, buffer))
			{
			}
			httpd_resp_set_type(request, "text/plain");
			httpd_resp_set_status(request, status);
			return httpd_resp_sendstr(request, reason);
		}

		const char* ReceiveFirmware(httpd_req_t* request, esp_ota_handle_t update)
		{
			std::size_t missing = request->content_len;
			std::size_t filled = 0;
			bool is_checked = false;
			while (0 < missing)
			{
				const int count = Receive(request, std::span(buffer).subspan(filled, std::min(missing, buffer.size() - filled)));
				if (0 >= count)
				{
					return "the connection was lost";
				}
				filled += static_cast<std::size_t>(count);
				missing -= static_cast<std::size_t>(count);

				if (!is_checked && (FIRST_PART_SIZE <= filled))
				{
					esp_app_desc_t description{};
					std::memcpy(&description, buffer.data() + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t), sizeof(description));
					if ((ESP_APP_DESC_MAGIC_WORD != description.magic_word) || (0 != std::strncmp(description.project_name, esp_app_get_description()->project_name, sizeof(description.project_name))))
					{
						return "this is not a firmware file of the heater bridge";
					}
					is_checked = true;
				}

				if (is_checked && ((buffer.size() == filled) || (0 == missing)))
				{
					if (ESP_OK != esp_ota_write(update, buffer.data(), filled))
					{
						return "the file is damaged or for another chip";
					}
					filled = 0;
				}
			}
			return is_checked ? nullptr : "the file is too short";
		}

		esp_err_t PostUpdate(httpd_req_t* request)
		{
			if (const char* const problem = CheckPin(request))
			{
				return Refuse(request, "403 Forbidden", problem);
			}
			if (AppCopy()->IsHeating())
			{
				return Refuse(request, "400 Bad Request", "a heater is on, switch the heat off first");
			}

			const auto* const target = esp_ota_get_next_update_partition(nullptr);
			esp_ota_handle_t update{};
			if ((nullptr == target) || (request->content_len > target->size))
			{
				return Refuse(request, "400 Bad Request", "the file is too large");
			}
			if (ESP_OK != esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &update))
			{
				return Refuse(request, "500 Internal Server Error", "the last update is not confirmed yet, try again in a minute");
			}
			if (const char* const problem = ReceiveFirmware(request, update))
			{
				esp_ota_abort(update);
				return Refuse(request, "400 Bad Request", problem);
			}
			if ((ESP_OK != esp_ota_end(update)) || (ESP_OK != esp_ota_set_boot_partition(target)))
			{
				return Refuse(request, "400 Bad Request", "the file is damaged or for another chip");
			}

			RestartSoon();
			httpd_resp_set_type(request, "text/plain");
			return httpd_resp_sendstr(request, "ok");
		}

		esp_err_t PostCommand(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);

			httpd_resp_set_type(request, "text/plain");
			if (const char* const problem = CheckPin(request))
			{
				httpd_resp_set_status(request, "403 Forbidden");
				return httpd_resp_sendstr(request, problem);
			}

			std::array<char, 160> text{};
			if (request->content_len >= text.size())
			{
				return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "too long");
			}

			std::size_t received = 0;
			while (received < request->content_len)
			{
				const int count = httpd_req_recv(request, text.data() + received, request->content_len - received);
				if (0 >= count)
				{
					return ESP_FAIL;
				}
				received += static_cast<std::size_t>(count);
			}

			const char* const result = RunCommand({ text.data(), received });
			if (0 != std::strcmp("ok", result))
			{
				httpd_resp_set_status(request, "400 Bad Request");
			}
			return httpd_resp_sendstr(request, result);
		}

		void Add(httpd_handle_t server, const char* path, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*))
		{
			httpd_uri_t route{};
			route.uri = path;
			route.method = method;
			route.handler = handler;
			ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
		}
	}

	void StartWebServer()
	{
		httpd_config_t config = HTTPD_DEFAULT_CONFIG();
		config.task_priority = WEB_PRIORITY;
		config.stack_size = 6'144;
		config.core_id = OTHER_CORE;
		config.max_uri_handlers = 12;
		config.lru_purge_enable = true;

		httpd_handle_t server = nullptr;
		ESP_ERROR_CHECK(httpd_start(&server, &config));
		Add(server, "/", HTTP_GET, GetPage);
		Add(server, "/font.woff2", HTTP_GET, GetFont);
		Add(server, "/api/state", HTTP_GET, GetState);
		Add(server, "/api/history", HTTP_GET, GetHistory);
		Add(server, "/api/trace", HTTP_GET, GetTrace);
		Add(server, "/api/bus", HTTP_GET, GetMessages);
		Add(server, "/api/settings", HTTP_GET, GetSettings);
		Add(server, "/api/update", HTTP_POST, PostUpdate);
		Add(server, "/api/command", HTTP_POST, PostCommand);
	}

}
// namespace HeaterBridge
