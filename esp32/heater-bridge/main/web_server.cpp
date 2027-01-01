#include "web_server.h"

#include <array>
#include <cstring>

#include "esp_check.h"
#include "esp_http_server.h"

#include "settings_store.h"
#include "shared_state.h"
#include "trace.h"

extern const char PAGE_START[] asm("_binary_index_html_start");
extern const char PAGE_END[] asm("_binary_index_html_end");

namespace HeaterBridge
{

	namespace
	{
		constexpr unsigned WEB_PRIORITY{ 5 };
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

		esp_err_t GetState(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			return SendJson(request, WriteFullState(buffer));
		}

		esp_err_t GetHistory(httpd_req_t* request)
		{
			Trace::ScopedZone zone(Trace::Zone::WebRequest, Trace::Track::Web);
			std::size_t size = 0;
			{
				LockedApp app;
				size = app->WriteHistory(buffer);
			}
			return SendJson(request, size);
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
		config.lru_purge_enable = true;

		httpd_handle_t server = nullptr;
		ESP_ERROR_CHECK(httpd_start(&server, &config));
		Add(server, "/", HTTP_GET, GetPage);
		Add(server, "/api/state", HTTP_GET, GetState);
		Add(server, "/api/history", HTTP_GET, GetHistory);
		Add(server, "/api/trace", HTTP_GET, GetTrace);
		Add(server, "/api/command", HTTP_POST, PostCommand);
	}

}
// namespace HeaterBridge
