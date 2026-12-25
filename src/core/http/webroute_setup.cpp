#include <filesystem>
#include <format>
#include <source_location>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "http/server/make_response.h"
#include "http/server/routing/routing.h"
#include "http/webroute_admin_helpers.h"
#include "http/webroute_setup.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "serial/serial_port_list.h"
#include "setup/listen_test.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::HTTP
{

	namespace
	{
		namespace fs = std::filesystem;

		HTTP::Response MethodNotAllowed(const HTTP::Request& req, std::string_view allowed)
		{
			return MakeErrorResponse(req, HTTP::Status::method_not_allowed, "method_not_allowed", std::format("Method not allowed. Use {}.", allowed), { { "allowed", std::string{ allowed } } });
		}

		// Why this client cannot change the settings; empty when it can.
		std::string_view ChangeBlockedBy(const SetupRouteContext& context, const SetupRouteContext::ConnectionState& connection)
		{
			if (context.Saved.File.empty())
			{
				return "no_settings_file";
			}
			if (!context.AuthEnabled && (0 < connection.MessagesReceived))
			{
				return "authentication_needed";
			}
			return {};
		}

		HTTP::Response MakeChangeBlockedResponse(const HTTP::Request& req, std::string_view reason)
		{
			return ("no_settings_file" == reason)
				? MakeErrorResponse(req, HTTP::Status::conflict, reason, "There is no place to save settings. Set --settings-file.")
				: MakeErrorResponse(req, HTTP::Status::forbidden, reason, "The controller is connected, so a change of its setup needs --auth-mode enabled.");
		}

		// Two names of one device, such as a /dev/serial/by-id link, are the same port.
		bool IsSamePort(const std::string& left, const std::string& right)
		{
			std::error_code ec;
			return (left == right) || (!left.empty() && !right.empty() && fs::equivalent(left, right, ec));
		}

		// The saved settings as they are on disk now; those of the start when they cannot be read.
		Options::SettingsEntries SettingsOnDisk(const SetupRouteContext& context)
		{
			return Options::ReadSavedSettings(context.Saved.File).value_or(context.Saved.Entries);
		}
	}
	// unnamed namespace

	//=========================================================================
	// /api/setup
	//=========================================================================

	WebRoute_Setup::WebRoute_Setup(std::shared_ptr<const SetupRouteContext> context) :
		m_Context(std::move(context))
	{
	}

	HTTP::Response WebRoute_Setup::OnRequest(const HTTP::Request& req)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_Setup::OnRequest", std::source_location::current());

		if ((Verbs::get != req.method()) && (Verbs::put != req.method()))
		{
			return MethodNotAllowed(req, "GET, PUT");
		}

		const auto connection = m_Context->Connection();
		const auto blocked_by = ChangeBlockedBy(*m_Context, connection);

		auto saved = m_Context->Saved;
		saved.Entries = SettingsOnDisk(*m_Context);

		auto settings = m_Context->Evaluate(saved.Entries);
		if (!settings.has_value())
		{
			// The start ignored them for the same reason. Show what the application has without them.
			LogWarning(Channel::Web, std::format("Setup: the saved settings are not used: {}", settings.error()));
			settings = m_Context->Evaluate({});
			if (!settings.has_value())
			{
				return MakeErrorResponse(req, HTTP::Status::internal_server_error, "settings_unreadable", settings.error());
			}
		}

		if (Verbs::get == req.method())
		{
			const nlohmann::json status
			{
				{ "needed", 0 == connection.MessagesReceived },
				{ "connected", connection.Open },
				{ "connection_error", connection.Error.empty() ? nlohmann::json(nullptr) : nlohmann::json(connection.Error) },
				{ "messages_received", connection.MessagesReceived },
				{ "change_blocked", blocked_by.empty() ? nlohmann::json(nullptr) : nlohmann::json(blocked_by) },
				{ "restart_required", saved.Entries != m_Context->Saved.Entries },
				{ "locked", Setup::LockedGroups(saved) },
				{ "settings", Setup::ToJson(*settings) }
			};
			return MakeJsonResponse(req, HTTP::Status::ok, status.dump());
		}

		if (!blocked_by.empty())
		{
			return MakeChangeBlockedResponse(req, blocked_by);
		}

		const auto body = nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false);
		const auto entries = Setup::ApplySetupRequest(body, saved, *settings, m_Context->Saved.File.parent_path());
		if (!entries.has_value())
		{
			const auto status = ("setting_locked" == entries.error().Code) ? HTTP::Status::conflict : HTTP::Status::bad_request;
			return MakeErrorResponse(req, status, entries.error().Code, entries.error().Message);
		}

		// Never save settings that would keep the application from starting.
		if (const auto result = m_Context->Evaluate(*entries); !result.has_value())
		{
			return MakeErrorResponse(req, HTTP::Status::unprocessable_entity, "settings_invalid", result.error());
		}
		if (const auto written = Options::WriteSavedSettings(m_Context->Saved.File, *entries); !written.has_value())
		{
			LogError(Channel::Web, std::format("Setup: failed to save the settings: {}", written.error()));
			return MakeErrorResponse(req, HTTP::Status::internal_server_error, "settings_write_failed", written.error());
		}

		LogInfo(Channel::Web, std::format("Setup: settings saved in {}; they apply after a restart", m_Context->Saved.File.string()));
		if (nullptr != m_Context->Audit)
		{
			m_Context->Audit->Record(MakeAdminAuditEvent(Routing::CurrentSubject().Id, "setup.saved", "settings", "", Routing::CurrentPeerIp(), ""));
		}
		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "restart_required", *entries != m_Context->Saved.Entries } }.dump());
	}

	//=========================================================================
	// /api/setup/serial-ports
	//=========================================================================

	HTTP::Response WebRoute_SetupSerialPorts::OnRequest(const HTTP::Request& req)
	{
		if (Verbs::get != req.method())
		{
			return MethodNotAllowed(req, "GET");
		}

		auto ports = nlohmann::json::array();
		for (const auto& port : Serial::ListSerialPorts())
		{
			ports.push_back({ { "name", port.Name }, { "description", port.Description } });
		}
		return MakeJsonResponse(req, HTTP::Status::ok, nlohmann::json{ { "ports", std::move(ports) } }.dump());
	}

	//=========================================================================
	// /api/setup/test
	//=========================================================================

	WebRoute_SetupTest::WebRoute_SetupTest(std::shared_ptr<const SetupRouteContext> context) :
		m_Context(std::move(context))
	{
	}

	void WebRoute_SetupTest::OnRequestAsync(const HTTP::Request& req, AsyncCompletion complete)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("WebRoute_SetupTest::OnRequestAsync", std::source_location::current());

		if (Verbs::post != req.method())
		{
			complete(MethodNotAllowed(req, "POST"));
			return;
		}

		const auto state = m_Context->Connection();
		if (const auto blocked_by = ChangeBlockedBy(*m_Context, state); !blocked_by.empty())
		{
			complete(MakeChangeBlockedResponse(req, blocked_by));
			return;
		}

		const auto connection = Setup::ConnectionFromJson(nlohmann::json::parse(req.body(), nullptr, /*allow_exceptions=*/false));
		if (!connection.has_value())
		{
			complete(MakeErrorResponse(req, HTTP::Status::bad_request, connection.error().Code, connection.error().Message));
			return;
		}

		// Two readers on one port each get only a part of the data.
		if (const auto running = m_Context->Evaluate(m_Context->Saved.Entries); state.Open && running.has_value()
			&& (connection->RemoteSerialPort == running->Connection.RemoteSerialPort) && (!connection->RemoteSerialPort.empty() || IsSamePort(connection->SerialPort, running->Connection.SerialPort)))
		{
			complete(MakeErrorResponse(req, HTTP::Status::conflict, "connection_in_use", "The application uses this connection now.", { { "messages_received", state.MessagesReceived } }));
			return;
		}
		if (*m_Running)
		{
			complete(MakeErrorResponse(req, HTTP::Status::conflict, "test_running", "Another connection test is not finished."));
			return;
		}

		*m_Running = true;

		HTTP::Request context{ req.method(), req.target(), req.version() };
		context.keep_alive(req.keep_alive());

		m_Context->Offload->Run(m_Context->Executor,
			[connection = *connection, duration = m_Context->ListenDuration]() { return Setup::RunListenTest(connection, duration); },
			[running = m_Running, request = std::move(context), complete = std::move(complete)](const Setup::ListenTestResult& result)
			{
				*running = false;
				const nlohmann::json answer
				{
					{ "outcome", Setup::ToString(result.Outcome) },
					{ "detail", result.Detail.empty() ? nlohmann::json(nullptr) : nlohmann::json(result.Detail) },
					{ "bytes_received", result.BytesReceived },
					{ "messages_received", result.MessagesReceived }
				};
				complete(MakeJsonResponse(request, HTTP::Status::ok, answer.dump()));
			});
	}

	HTTP::Response WebRoute_SetupTest::OnRequest(const HTTP::Request& req)
	{
		// IsAsyncRoute() means the router never dispatches here.
		return MakeErrorResponse(req, HTTP::Status::internal_server_error, "not_dispatchable", "the connection test is a deferred-response route");
	}

}
// namespace AqualinkAutomate::HTTP
